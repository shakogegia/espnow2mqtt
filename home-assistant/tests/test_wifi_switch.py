"""A bridge that changes from its USB cable to Wi-Fi, with a stand-in for its firmware for Wi-Fi.

What it has on the cable before is the bridge's real program, as in test_usb_bridge.py. ESPHome is
the stand-in of test_handover.py.
"""

import asyncio
from dataclasses import replace
import hashlib
import json
import logging
import os
from pathlib import Path

from homeassistant.components import zeroconf
from homeassistant.config_entries import SOURCE_RECONFIGURE, SOURCE_ZEROCONF
from homeassistant.data_entry_flow import FlowResultType
import pytest
from zeroconf import ServiceInfo

from custom_components.espnow2mqtt import handover, improv, usb_bridge, wifi_switch
from custom_components.espnow2mqtt.const import DOMAIN
from test_handover import FOUND as ANOTHER, esphome  # noqa: F401
from test_usb_bridge import (  # noqa: F401
    MAC,
    board,
    bridge,
    broker,
    entry,
    fast,
    publish_firmware,
    until,
    usb,
    website,
)
from test_usb_switch import WifiBoard, answer

FOUND = replace(ANOTHER, properties={**ANOTHER.properties, "mac": MAC})
FIND = wifi_switch.async_find_in_network
PASSWORD = "correct horse"
MQTT_LOGIN = {"host": "192.0.2.7", "port": 1883, "username": "sim-user", "password": "sim-pass"}
FIRMWARE = b"firmware with Wi-Fi" + bytes(5000)
ERROR = b"IMPROV\x01\x02\x01\x03"
ERROR += bytes([sum(ERROR) % 256]) + b"\n"
JOINED = answer("https://my.home-assistant.io/redirect/integrations/", command=1)


class JoiningBoard(WifiBoard):
    """The firmware for Wi-Fi, which writes the password into its log."""

    result = JOINED

    def read(self):
        super().read()
        start = self.heard.find(b"IMPROV\x01\x03")
        if start >= 0 and self.heard.endswith(b"\n"):
            body = self.heard[start + 9 : -2]
            self.heard = b""
            name = body[3 : 3 + body[2]]
            self.wifi = name.decode(), body[4 + len(name) :].decode()
            log = f"[D][improv]: SSID={self.wifi[0]}, password=\x1b[8m{self.wifi[1]}\x1b[28m\r\n"
            self.write(log.encode() + self.result)

    def write(self, data):
        os.write(self.master, data)


@pytest.fixture(autouse=True)
def impatient(monkeypatch):
    monkeypatch.setattr(usb_bridge, "NO_ANSWER_AFTER", 0.3)
    monkeypatch.setattr(improv, "ASK_EVERY", 0.2)
    monkeypatch.setattr(improv, "ANSWER_TIMEOUT", 0.4)
    monkeypatch.setattr(wifi_switch, "RETRY_AFTER", 0.05)
    monkeypatch.setattr(wifi_switch, "START_TIMEOUT", 5)
    monkeypatch.setattr(handover, "POLL", 0)
    monkeypatch.setattr(handover, "CONNECT_TIMEOUT", 0.2)

    async def find(hass, name):
        assert name == "espnow2mqtt-0d0e0f"
        return FOUND

    monkeypatch.setattr(wifi_switch, "async_find_in_network", find)


@pytest.fixture(autouse=True)
def wifi_firmware(website, aioclient_mock):
    ota = {"path": "bridge-esp32c3.ota.bin", "md5": hashlib.md5(FIRMWARE).hexdigest()}
    builds = [{"chipFamily": "ESP32-C3", "ota": ota}]
    manifest = "https://example.com/manifest.json"
    aioclient_mock.get(manifest, json={"version": "1.3.0", "builds": builds})
    aioclient_mock.get("https://example.com/bridge-esp32c3.ota.bin", content=FIRMWARE)


@pytest.fixture
async def restarts(entry, board):
    """Give the board its other firmware when the bridge has restarted with it."""
    boards = []

    async def restart():
        await until(lambda: usb(entry)["state"] == "switching")
        await until(lambda: entry.runtime_data.usb.async_get(MAC) is None)
        # A real board takes longer to start than this message
        await until(lambda: not entry.runtime_data.is_online(MAC))
        board.unplug()
        boards.append(JoiningBoard(board.port))

    task = asyncio.create_task(restart())
    yield boards
    task.cancel()
    if boards and not board.program:
        boards[0].unplug()


async def open_form(hass, entry):
    flows = hass.config_entries.subentries
    (subentry,) = entry.subentries.values()
    menu = await flows.async_init(
        (entry.entry_id, "usb_bridge"),
        context={"source": SOURCE_RECONFIGURE, "subentry_id": subentry.subentry_id},
    )
    assert menu["type"] is FlowResultType.MENU
    form = await flows.async_configure(menu["flow_id"], {"next_step_id": "wifi"})
    if form["step_id"] == "login":
        # Nobody has typed the MQTT login for a bridge on Wi-Fi yet
        form = await flows.async_configure(form["flow_id"], MQTT_LOGIN)
    assert form["step_id"] == "wifi"
    return form


async def submit(hass, form, name="Attic", password=PASSWORD):
    """Fill in the form, and wait for the end of the progress."""
    flows = hass.config_entries.subentries
    values = {"ssid": name, "password": password}
    result = await flows.async_configure(form["flow_id"], values)
    async with asyncio.timeout(15):
        while result["type"] in (FlowResultType.SHOW_PROGRESS, FlowResultType.SHOW_PROGRESS_DONE):
            await asyncio.sleep(0.05)
            result = await flows.async_configure(form["flow_id"])
    return result


def suggested(form):
    return {
        str(key): (key.description or {}).get("suggested_value")
        for key in form["data_schema"].schema
    }


async def test_a_bridge_changes_to_wifi(hass, entry, bridge, esphome, restarts, caplog):
    caplog.set_level(logging.DEBUG)
    result = await submit(hass, await open_form(hass, entry))
    assert (result["type"], result["reason"]) == (FlowResultType.ABORT, "uses_wifi")
    assert restarts[0].wifi == ("Attic", PASSWORD)
    assert not entry.subentries
    (added,) = hass.config_entries.async_entries("esphome")
    ((action, login),) = esphome.logins
    assert (action, login) == ("connect_mqtt", MQTT_LOGIN)
    assert entry.data["mqtt"] == MQTT_LOGIN  # for the next bridge
    assert PASSWORD not in caplog.text
    assert PASSWORD not in json.dumps([dict(added.data), dict(entry.data), dict(entry.options)])
    assert not hass.config_entries.flow.async_progress_by_handler(DOMAIN)


async def test_a_wrong_password_and_then_the_right_one(hass, entry, bridge, esphome, restarts):
    JoiningBoard.result = ERROR
    try:
        form = await submit(hass, await open_form(hass, entry))
    finally:
        JoiningBoard.result = JOINED
    assert form["errors"] == {"base": "no_wifi"}
    assert suggested(form) == {"ssid": "Attic", "password": None}
    assert entry.subentries

    # The bridge has the other firmware already
    result = await submit(hass, form, password="")
    assert result["reason"] == "uses_wifi"
    assert restarts[0].wifi == ("Attic", "")


async def test_the_way_back_when_it_does_not_get_to_mqtt(
    hass, entry, bridge, esphome, restarts, board
):
    esphome.answers = [(False, "The MQTT server refused the user name or the password")]
    form = await submit(hass, await open_form(hass, entry))
    # It asks for the login again, and has not kept the one that didn't work
    assert (form["step_id"], form["errors"]) == ("login", {"base": "no_mqtt"})
    assert "user name" in form["description_placeholders"]["detail"]
    assert suggested(form) == {
        "host": "192.0.2.7",
        "port": 1883,
        "username": "sim-user",
        "password": None,
    }
    assert "mqtt" not in entry.data
    # Only its owner removes what ESPHome's integration has of it
    assert hass.config_entries.async_entries("esphome") == [esphome.entry]
    restarts[0].unplug()
    board.plug_in()
    await until(lambda: usb(entry)["state"] == "connected")
    await until(lambda: bridge()["online"])


async def test_a_bridge_that_is_not_in_the_network(hass, entry, bridge, restarts, monkeypatch):
    async def find(hass, name):
        await until(lambda: not bridge()["online"])  # on its cable, as Home Assistant has heard
        return

    monkeypatch.setattr(wifi_switch, "async_find_in_network", find)
    form = await submit(hass, await open_form(hass, entry))
    assert form["errors"] == {"base": "not_found"}
    # It still has its MQTT login from the time before the cable
    monkeypatch.setattr(entry.runtime_data, "is_online", lambda mac: mac == MAC)
    result = await submit(hass, form)
    assert result["reason"] == "uses_wifi"
    assert not entry.subentries


async def test_the_search_in_the_network(hass, monkeypatch):
    answers = [True, False]

    class Service(ServiceInfo):
        async def async_request(self, network, timeout):
            assert (network, timeout) == ("network", 45000)
            return answers.pop(0)

    def service(kind, name):
        assert name == "espnow2mqtt-0d0e0f._esphomelib._tcp.local."
        address = [bytes([192, 0, 2, 5])]
        server = "espnow2mqtt-0d0e0f.local."
        return Service(kind, name, 6053, addresses=address, server=server, properties={"mac": MAC})

    async def instance(hass):
        return "network"

    monkeypatch.setattr("zeroconf.asyncio.AsyncServiceInfo", service)
    monkeypatch.setattr(zeroconf, "async_get_instance", instance)
    found = await FIND("hass", "espnow2mqtt-0d0e0f")
    assert (found.host, found.port, found.properties) == ("192.0.2.5", 6053, {"mac": MAC})
    assert await FIND("hass", "espnow2mqtt-0d0e0f") is None


async def test_what_changes_nothing(hass, entry, bridge, board, aioclient_mock):
    form = await open_form(hass, entry)
    for name, password in (("ä" * 17, ""), ("", ""), ("Attic", "x" * 65)):
        form = await submit(hass, form, name, password)
        assert form["errors"] == {"base": "invalid_wifi"}

    found = entry.runtime_data.usb.async_get(MAC)
    for manifest, error in (
        ("", "own_firmware"),
        ("https://example.com/none/manifest-usb.json", "refused"),
    ):
        found.info["manifest"] = manifest
        aioclient_mock.get("https://example.com/none/manifest.json", status=404)
        form = await submit(hass, form)
        assert form["errors"] == {"base": error}
    assert bridge()["online"]


async def test_an_older_bridge(hass, entry, bridge, monkeypatch):
    async def ask(request, values):
        raise handover.HandoverError("refused", wifi_switch.TOO_OLD)

    monkeypatch.setattr(entry.runtime_data.usb.async_get(MAC), "async_ask", ask)
    form = await submit(hass, await open_form(hass, entry))
    assert form["errors"] == {"base": "too_old"}


async def test_it_goes_on_without_the_dialog(hass, entry, bridge, esphome, restarts, monkeypatch):
    may_go_on = asyncio.Event()

    async def find(hass, name):
        await may_go_on.wait()
        return FOUND

    monkeypatch.setattr(wifi_switch, "async_find_in_network", find)
    flows = hass.config_entries.subentries
    form = await open_form(hass, entry)
    await flows.async_configure(form["flow_id"], {"ssid": "Attic", "password": PASSWORD})
    await until(lambda: usb(entry)["state"] == "switching")
    flows.async_abort(form["flow_id"])
    # Somebody who tries again hears that
    again = await submit(hass, await open_form(hass, entry))
    assert again["errors"] == {"base": "busy"}
    may_go_on.set()
    await until(lambda: not entry.subentries)
    assert hass.config_entries.async_entries("esphome")
    result = await submit(hass, again)
    assert result["reason"] == "uses_wifi"


async def test_the_offer_to_set_up_the_bridge_goes(hass, entry, bridge, esphome, restarts):
    flows = hass.config_entries.flow
    offer = asyncio.create_task(
        flows.async_init(DOMAIN, context={"source": SOURCE_ZEROCONF}, data=FOUND)
    )
    await submit(hass, await open_form(hass, entry))
    await offer
    assert not flows.async_progress_by_handler(DOMAIN)


def test_the_password_is_in_no_text():
    assert PASSWORD not in repr(wifi_switch.Wifi("Attic", PASSWORD))


def test_every_error_has_its_text():
    file = Path(wifi_switch.__file__).parent / "translations" / "en.json"
    texts = json.loads(file.read_text())["config_subentries"]["usb_bridge"]["error"]
    assert {
        "invalid_wifi", "no_wifi", "no_cable", "own_firmware", "too_old", "refused", "not_found",
        "not_added", "no_mqtt", "mqtt_missing", "busy", "unknown",
    } <= set(texts)  # fmt: skip


def test_the_bridge_says_that_it_is_too_old():
    source = Path(__file__).parents[2] / "components" / "espnow2mqtt" / "usb_connection.cpp"
    assert f'"{wifi_switch.TOO_OLD}"' in source.read_text()
