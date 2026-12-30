"""A bridge on a USB cable, with the bridge's real program, a real broker and a serial port.

Only the radio and the device behind it are simulated. See test/bridge_component/usb_bridge.cpp.
"""

import asyncio
import contextlib
import getpass
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import tty
from types import SimpleNamespace

from homeassistant.components import mqtt
from homeassistant.components.mqtt import client
from homeassistant.config_entries import SOURCE_RECONFIGURE, SOURCE_USER
from homeassistant.core import callback
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import device_registry as dr, entity_registry as er, issue_registry as ir
from homeassistant.helpers.event import async_track_state_change_event
from homeassistant.setup import async_setup_component
from homeassistant.util import dt as dt_util
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    mock_integration,
)

from custom_components.espnow2mqtt import (
    bridge_actions,
    hub as hub_module,
    model,
    update as update_module,
    usb_bridge,
    usb_bridges,
    usb_broker,
    usb_link,
)
from custom_components.espnow2mqtt.const import DOMAIN
from esphome_standin import Bridge as EsphomeBridge

ROOT = Path(__file__).parents[2]
PROGRAM = ROOT / "build" / "usb_bridge"
MAC = "3485180d0e0f"
TIMEOUT = 8  # seconds


MANIFEST = "https://example.com/manifest-usb.json"  # as the program says


def publish_firmware(
    aioclient_mock, firmware=b"firmware 1.3.0 " + bytes(10000), version="1.3.0", **ota
):
    """Put a release on the website."""
    ota = {
        "path": "bridge-usb-esp32c3.ota.bin",
        "md5": hashlib.md5(firmware).hexdigest(),
        "release_url": "https://example.com/releases/1.3.0",
        **ota,
    }
    builds = [{"chipFamily": "ESP32", "ota": {}}, {"chipFamily": "ESP32-C3", "ota": ota}]
    aioclient_mock.clear_requests()
    aioclient_mock.get(MANIFEST, json={"version": version, "builds": builds})
    aioclient_mock.get("https://example.com/bridge-usb-esp32c3.ota.bin", content=firmware)


@pytest.fixture(autouse=True)
def website(aioclient_mock):
    publish_firmware(aioclient_mock)


@pytest.fixture(autouse=True)
def fast(monkeypatch, enable_custom_integrations, socket_enabled):
    monkeypatch.setattr(hub_module, "NOTIFY_DELAY", 0)
    monkeypatch.setattr(usb_bridge, "RETRY_AFTER", 0.1)
    monkeypatch.setattr(usb_bridge, "LOOK_EVERY", 0.2)
    monkeypatch.setattr(client, "RECONNECT_INTERVAL_SECONDS", 1)
    # It waits so long for an answer of the old broker before it subscribes on the new one
    monkeypatch.setattr(client, "TIMEOUT_ACK", 1)


class Mosquitto:
    """The broker, with a login."""

    def __init__(self, tmp_path):
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            self.port = probe.getsockname()[1]
        passwords = tmp_path / "passwords"
        subprocess.run(
            ["mosquitto_passwd", "-b", "-c", passwords, "sim-user", "sim-password"], check=True
        )
        passwords.chmod(0o644)
        self.config = tmp_path / "mosquitto.conf"
        self.config.write_text(
            f"user {getpass.getuser()}\nlistener {self.port} 127.0.0.1\n"
            f"allow_anonymous false\npassword_file {passwords}\n"
        )
        self.process = None

    async def start(self):
        self.process = subprocess.Popen(
            [shutil.which("mosquitto") or "/usr/sbin/mosquitto", "-c", self.config],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        async with asyncio.timeout(TIMEOUT):
            while True:
                with (
                    contextlib.suppress(OSError),
                    socket.create_connection(("127.0.0.1", self.port)),
                ):
                    return
                await asyncio.sleep(0.02)

    def stop(self):
        self.process.terminate()
        self.process.wait()


class Board:
    """The bridge's program, on a serial port that has the same name after each plug."""

    def __init__(self, port):
        self.port = port
        self.program = None

    def plug_in(self):
        master, slave = os.openpty()
        tty.setraw(slave)
        self.port.unlink(missing_ok=True)
        self.port.symlink_to(os.ttyname(slave))
        self.program = subprocess.Popen(
            [PROGRAM],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            env={"E2M_CABLE": str(master), "PATH": ""},
            pass_fds=[master],
        )
        os.close(master)
        # The other end stays open, or the program couldn't write before Home Assistant is there
        self.slave = slave

    def unplug(self):
        """End the program, which also closes the port."""
        self.program.stdin.close()
        output = self.program.stdout.read().decode()
        self.program.stdout.close()
        assert self.program.wait() == 0, output
        self.program = None
        os.close(self.slave)
        self.port.unlink()

    def happens(self, what):
        self.program.stdin.write(f"{what}\n".encode())
        self.program.stdin.flush()


@pytest.fixture
async def broker(tmp_path):
    broker = Mosquitto(tmp_path)
    await broker.start()
    yield broker
    broker.stop()


@pytest.fixture
def board(tmp_path):
    board = Board(tmp_path / "usb-Espressif-if00")
    board.plug_in()
    yield board
    if board.program:
        board.unplug()


@pytest.fixture
async def entry(hass, broker, hass_storage, mock_hass_config):
    server = MockConfigEntry(
        domain=mqtt.DOMAIN,
        data={
            mqtt.CONF_BROKER: "127.0.0.1",
            "port": broker.port,
            "username": "sim-user",
            "password": "sim-password",
            "protocol": "5",
        },
        version=mqtt.CONFIG_ENTRY_VERSION,
        minor_version=mqtt.CONFIG_ENTRY_MINOR_VERSION,
    )
    server.add_to_hass(hass)
    assert await hass.config_entries.async_setup(server.entry_id)
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    yield entry
    assert await hass.config_entries.async_unload(entry.entry_id)
    assert await hass.config_entries.async_unload(server.entry_id)


async def until(condition):
    async with asyncio.timeout(TIMEOUT):
        while not condition():
            await asyncio.sleep(0.02)


async def choose(hass, entry, port, **context):
    """Go through the dialog that adds or moves a bridge."""
    flows = hass.config_entries.subentries
    form = await flows.async_init(
        (entry.entry_id, "usb_bridge"), context={"source": SOURCE_USER, **context}
    )
    if form["type"] is FlowResultType.MENU:
        form = await flows.async_configure(form["flow_id"], {"next_step_id": "port"})
    assert form["type"] is FlowResultType.FORM
    return await flows.async_configure(form["flow_id"], {"port": str(port)})


@pytest.fixture
async def bridge(hass, entry, board):
    """Return what the page shows about a bridge that the user has just added."""
    result = await choose(hass, entry, board.port)
    assert result["type"] is FlowResultType.CREATE_ENTRY

    def snapshot():
        bridges = entry.runtime_data.snapshot()["bridges"]
        return bridges[0] if bridges else {"online": False, "mac": None, "health": {}}

    await until(lambda: snapshot()["online"] and snapshot()["mac"] and snapshot()["health"])
    return snapshot


def usb(entry):
    (bridge,) = entry.runtime_data.snapshot()["usb"]
    return bridge


async def test_a_new_bridge_comes_online(hass, entry, board, bridge):
    (subentry,) = entry.subentries.values()
    assert subentry.unique_id == MAC
    assert dict(subentry.data) == {"port": str(board.port)}
    assert usb(entry) == {
        "id": subentry.subentry_id,
        "entry_id": entry.entry_id,
        "mac": MAC,
        "title": "USB bridge 0d0e0f",
        "port": str(board.port),
        "state": "connected",
        "detail": "",
        "chip": "ESP32-C3",
        "version": "1.2.3",
        "can_use_wifi": True,
    }
    assert bridge()["mac"] == MAC
    assert bridge()["port"] == str(board.port)
    assert bridge()["health"]["channel"] == 1
    await until(lambda: bridge()["health"].get("temperature") == 42)
    assert "wifi_rssi" not in bridge()["health"]
    # It got the key for its backup without a question
    await until(lambda: bridge()["backup_state"] == "none")
    assert bridge()["backup_error"] is None


async def test_a_device_works_through_the_cable(hass, entry, board, bridge):
    hub = entry.runtime_data
    await hub.bridge_actions.async_pair("bridge", "")
    await until(lambda: bridge()["pairing"]["status"] == "open")
    board.happens("pair")
    await until(lambda: hub.snapshot()["devices"])
    entities = er.async_get(hass)

    def entity(platform, key):
        return entities.async_get_entity_id(platform, "mqtt", f"espnow2mqtt_020000000001_{key}")

    await until(lambda: entity("switch", "relay") and entity("event", "button"))
    relay, button = entity("switch", "relay"), entity("event", "button")
    await until(lambda: hass.states.get(relay) and hass.states.get(relay).state != "unavailable")
    await hass.services.async_call("switch", "turn_on", {"entity_id": relay}, blocking=True)
    await until(lambda: hass.states.get(relay).state == "on")
    board.happens("press")
    await until(lambda: hass.states.get(button).attributes.get("event_type") == "press")


async def test_what_the_page_sets(hass, entry, board, bridge, hass_ws_client, monkeypatch):
    page = await hass_ws_client(hass)

    async def ask(kind, **values):
        await page.send_json_auto_id({"type": f"{DOMAIN}/{kind}", "bridge": "bridge", **values})
        return await page.receive_json()

    assert bridge()["can_set_channel"]
    assert (await ask("set_channel", channel=11))["success"]
    await until(lambda: bridge()["health"]["channel"] == 11)
    assert not (await ask("set_channel", channel=14))["success"]
    await until(lambda: bridge()["health"].get("max_channel") == 13)
    for country, more in (("US", "country"), (None, "no_country"), ("DE", "allowed")):
        hass.config.country = country
        assert bridge()["more_channels"] == more
        answer = await ask("set_channel", channel=13)
        assert answer["success"] == (more == "allowed")
        if not answer["success"]:
            assert answer["error"]["translation_key"] == f"channel_{more}"
    await until(lambda: bridge()["health"]["channel"] == 13)
    # Somebody who moves can stay on it, and the page never suggests it
    hass.config.country = "US"
    assert (await ask("set_channel", channel=13))["success"]
    assert (await ask("suggest_channel"))["result"]["channel"] in (1, 6, 11)
    assert (await ask("set_channel", channel=11))["success"]

    monkeypatch.setattr("custom_components.espnow2mqtt.bridge_actions.ANTENNA_TEST", 0)
    assert bridge()["antenna"]["can_set"]
    assert (await ask("set_antenna", low=[3], high=[10]))["success"]
    await until(lambda: (bridge()["antenna"]["low"], bridge()["antenna"]["high"]) == ([3], [10]))
    answer = await ask("set_antenna", low=[], high=[14])
    assert "flash memory" in answer["error"]["message"]
    assert (await ask("set_antenna", low=[], high=[]))["success"]
    await until(lambda: not bridge()["antenna"]["low"])

    assert bridge()["led"]["can_set"]
    assert (await ask("set_led", pin=8, inverted=True))["success"]
    await until(lambda: bridge()["led"]["pin"] == 8 and bridge()["led"]["inverted"])
    answer = await ask("set_led", pin=12)
    assert "flash memory" in answer["error"]["message"]
    assert bridge()["led"]["can_set_color"]
    assert (await ask("set_led", pin=5, color=True))["success"]
    await until(lambda: bridge()["led"]["pin"] == 5 and bridge()["led"]["color"])
    assert (await ask("set_led", pin=None, color=True))["success"]
    await until(lambda: bridge()["led"]["pin"] is None and not bridge()["led"]["color"])
    # Wi-Fi's login is none of its business
    assert not (await ask("connect_bridge"))["success"]


async def test_it_suggests_a_channel(hass, entry, bridge, hass_ws_client):
    page = await hass_ws_client(hass)

    async def ask(kind, **values):
        await page.send_json_auto_id({"type": f"{DOMAIN}/{kind}", "bridge": "bridge", **values})
        return await page.receive_json()

    networks = {"1": 1, "6": 1, "11": 1}
    answer = await ask("suggest_channel")
    assert answer["result"] == {
        "channel": 6, "reason": "quietest", "current": 1, "networks": networks,
    }  # fmt: skip

    # What a device experiences counts more
    hub = entry.runtime_data
    hub._devices["020000000001"] = model.Device(
        "020000000001", "bridge", "Plug", "ESP32-C3", "", "", {}
    )
    contact = hub._contacts["020000000001"] = model.Contact(rssi=-50, loss=40)
    assert (await ask("set_channel", channel=6))["success"]
    assert contact.loss is None  # that was on channel 1
    contact.loss = 50
    answer = await ask("suggest_channel")
    assert (answer["result"]["channel"], answer["result"]["reason"]) == (11, "lossy")
    contact.loss = 0
    answer = await ask("suggest_channel")
    assert (answer["result"]["channel"], answer["result"]["reason"]) == (6, "works")

    assert (await ask("pair", code=""))["success"]
    await until(lambda: bridge()["pairing"]["status"] == "open")
    answer = await ask("suggest_channel")
    assert "new device to pair" in answer["error"]["message"]


@pytest.fixture
async def update(hass, bridge):
    """Return the entity for the bridge's firmware, with an update."""
    await until(lambda: bridge()["update_entity"] and hass.states.get(bridge()["update_entity"]))
    return bridge()["update_entity"]


@pytest.fixture
async def services(hass):
    assert await async_setup_component(hass, "homeassistant", {})


async def install(hass, entity):
    await hass.services.async_call("update", "install", {"entity_id": entity}, blocking=True)


async def test_an_update_of_the_bridge(hass, entry, bridge, update):
    state = hass.states.get(update)
    assert state.state == "on"
    assert state.attributes["installed_version"] == "1.2.3"
    assert state.attributes["latest_version"] == "1.3.0"
    assert state.attributes["release_url"] == "https://example.com/releases/1.3.0"
    assert update == "update.usb_bridge_0d0e0f_firmware"

    seen = []
    async_track_state_change_event(hass, update, lambda event: seen.append(event.data["new_state"]))
    await install(hass, update)
    shown = [s.attributes["update_percentage"] for s in seen if s.attributes["in_progress"]]
    assert list(dict.fromkeys(shown)) == [0, 41, 82, 100]
    assert "unavailable" not in [s.state for s in seen]
    state = hass.states.get(update)
    assert (state.state, state.attributes["installed_version"]) == ("off", "1.3.0")
    assert usb(entry)["version"] == "1.3.0"
    await until(lambda: bridge()["online"])


@pytest.mark.parametrize(
    ("release", "reason"),
    [
        ({"firmware": b"a picture"}, "This is no firmware for this chip"),
        ({"md5": "0" * 32}, "The download is damaged"),
        ({"path": "http://example.com/other"}, "doesn't start with https://"),
        ({"path": "missing"}, "Can't download https://example.com/missing"),
    ],
)
async def test_an_update_that_fails(
    hass, services, entry, bridge, update, aioclient_mock, release, reason
):
    publish_firmware(aioclient_mock, **release)
    aioclient_mock.get("https://example.com/missing", status=404)
    await hass.services.async_call(
        "homeassistant", "update_entity", {"entity_id": update}, blocking=True
    )
    with pytest.raises(HomeAssistantError, match=re.escape(reason)):
        await install(hass, update)
    state = hass.states.get(update)
    assert state.state == "on"
    assert not state.attributes["in_progress"]
    assert bridge()["online"]


async def test_a_release_since_the_last_look(hass, entry, bridge, update, aioclient_mock):
    """The website has another file at the same address then."""
    newer = b"firmware 1.4.0 " + bytes(5000)
    publish_firmware(aioclient_mock, newer, version="1.4.0")
    assert hass.states.get(update).attributes["latest_version"] == "1.3.0"
    await install(hass, update)
    state = hass.states.get(update)
    assert (state.state, state.attributes["latest_version"]) == ("off", "1.4.0")
    assert usb(entry)["version"] == "1.4.0"


async def test_an_update_that_does_not_start(hass, bridge, update, aioclient_mock):
    publish_firmware(
        aioclient_mock, b"firmware 1.2.3 " + bytes(5000)
    )  # as if the old one came back
    with pytest.raises(HomeAssistantError, match="the bridge went back to the old one"):
        await install(hass, update)
    state = hass.states.get(update)
    assert (state.state, state.attributes["installed_version"]) == ("on", "1.2.3")
    assert not state.attributes["in_progress"]


async def test_no_internet_and_no_firmware(hass, services, bridge, update, aioclient_mock):
    async def look():
        await hass.services.async_call(
            "homeassistant", "update_entity", {"entity_id": update}, blocking=True
        )
        return hass.states.get(update).attributes["latest_version"]

    for answer in (
        {"exc": TimeoutError()},
        {"text": "<html>"},
        {"json": {"version": "2.0.0", "builds": []}},
    ):
        aioclient_mock.clear_requests()
        aioclient_mock.get(MANIFEST, **answer)
        assert await look() == "1.3.0"  # what it knows already


async def test_it_looks_again_soon_after_a_failure(
    hass, entry, board, aioclient_mock, monkeypatch, caplog
):
    """Home Assistant can start before its internet does."""
    monkeypatch.setattr(update_module, "RETRY_AFTER", 0.05)
    aioclient_mock.clear_requests()
    aioclient_mock.get(MANIFEST, exc=TimeoutError())
    await choose(hass, entry, board.port)
    firmware = "update.usb_bridge_0d0e0f_firmware"
    await until(lambda: aioclient_mock.call_count >= 3)
    assert hass.states.get(firmware).state == "unknown"
    warnings = [r for r in caplog.records if r.levelname == "WARNING" and MANIFEST in r.message]
    assert len(warnings) == 1
    publish_firmware(aioclient_mock)
    await until(lambda: hass.states.get(firmware).state == "on")
    calls = aioclient_mock.call_count
    await asyncio.sleep(0.5)
    assert aioclient_mock.call_count == calls


async def test_it_looks_when_the_bridge_is_back(hass, entry, board, bridge, update):
    """The bridge was away when it was time to look for the first time."""
    entity = entry.runtime_data.bridge_actions.usb_updates[MAC]
    board.unplug()
    await until(lambda: hass.states.get(update).state == "unavailable")
    entity._release = entity._attr_latest_version = None
    board.plug_in()
    await until(lambda: hass.states.get(update).state == "on")


async def test_the_button_that_looks_for_updates(
    hass, board, bridge, update, aioclient_mock, hass_ws_client, monkeypatch
):
    button = "button.usb_bridge_0d0e0f_check_for_updates"

    async def press():
        await hass.services.async_call("button", "press", {"entity_id": button}, blocking=True)

    monkeypatch.setattr(bridge_actions, "LOOK_EVERY", 0)
    page = await hass_ws_client(hass)

    async def open_page():
        """Look without the button."""
        calls = aioclient_mock.call_count
        await page.send_json_auto_id({"type": f"{DOMAIN}/subscribe"})
        await until(lambda: aioclient_mock.call_count > calls)

    def newest():
        return hass.states.get(update).attributes["latest_version"]

    await until(lambda: hass.states.get(button))
    entities = er.async_get(hass)
    assert entities.async_get(button).device_id == entities.async_get(update).device_id
    publish_firmware(aioclient_mock, version="1.4.0")
    await press()
    assert hass.states.get(update).attributes["latest_version"] == "1.4.0"
    publish_firmware(aioclient_mock, version="1.5.0")
    await open_page()
    await until(lambda: newest() == "1.5.0")
    publish_firmware(aioclient_mock, version="1.2.3")
    await open_page()
    await until(lambda: newest() == "1.2.3")
    aioclient_mock.clear_requests()
    aioclient_mock.get(MANIFEST, status=404)
    with pytest.raises(HomeAssistantError, match=f"Can't download {MANIFEST}"):
        await press()
    await open_page()
    assert newest() == "1.2.3"

    entities.async_update_entity(update, disabled_by=er.RegistryEntryDisabler.USER)
    await until(lambda: hass.states.get(update) is None)
    with pytest.raises(HomeAssistantError, match="Firmware entity of this bridge is disabled"):
        await press()
    board.unplug()
    await until(lambda: hass.states.get(button).state == "unavailable")


async def test_the_entry_from_its_time_on_wifi(hass, entry, bridge):
    """Only its owner removes it from ESPHome. A message asks for that until it is gone."""
    mock_integration(hass, MockModule("esphome"))
    hub = entry.runtime_data
    issues = ir.async_get(hass)
    other = MockConfigEntry(domain="esphome", unique_id="34:85:18:99:99:99")
    other.add_to_hass(hass)
    on_wifi = EsphomeBridge(hass, mac=MAC)
    old = on_wifi.add_entry(title="ESP-NOW Bridge 0d0e0f")
    on_wifi.connect()

    def issue():
        hub._find_problems(dt_util.utcnow())
        return issues.async_get_issue(DOMAIN, f"left_in_esphome_{MAC}")

    assert issue() is None  # ESPHome reaches it
    # What it left on MQTT goes too. See test_a_board_that_became_a_device
    assert hub._needs_no_offer(MAC, dt_util.utcnow())
    assert not hub._needs_no_offer("348518999999", dt_util.utcnow())
    on_wifi.disconnect()
    assert not issue().is_fixable
    assert issue().translation_placeholders["name"] == "ESP-NOW Bridge 0d0e0f"
    assert issue().learn_more_url == "homeassistant://config/integrations/integration/esphome"

    texts = json.loads((Path(hub_module.__file__).parent / "translations/en.json").read_text())
    assert "delete {name_in_text} there" in texts["issues"]["left_in_esphome"]["description"]
    assert "fix_flow" not in texts["issues"]["left_in_esphome"]
    # Nothing here removes it
    assert hass.config_entries.async_entries("esphome") == [other, old]
    await hass.config_entries.async_remove(old.entry_id)
    assert issue() is None
    assert bridge()["online"]


async def test_the_cable_goes_during_an_update(hass, board, bridge, update):
    def unplug(event):
        if event.data["new_state"].attributes["update_percentage"] == 41 and board.program:
            board.unplug()

    async_track_state_change_event(hass, update, callback(unplug))
    with pytest.raises(HomeAssistantError, match="doesn't answer on its USB port"):
        await install(hass, update)
    assert hass.states.get(update).state == "unavailable"
    board.plug_in()
    await until(lambda: hass.states.get(update).state == "on")
    await until(lambda: bridge()["online"])


async def test_home_assistant_restarts_during_an_update(hass, entry, bridge, update):
    restarts = []

    def restart(event):
        if event.data["new_state"].attributes.get("update_percentage") == 41 and not restarts:
            restarts.append(
                hass.async_create_task(hass.config_entries.async_reload(entry.entry_id))
            )

    async_track_state_change_event(hass, update, callback(restart))
    with pytest.raises(HomeAssistantError, match="doesn't answer on its USB port"):
        await install(hass, update)
    assert await restarts[0]
    # The bridge has forgotten the first part
    await until(lambda: bridge()["online"] and hass.states.get(update).state == "on")
    await install(hass, update)
    assert usb(entry)["version"] == "1.3.0"


async def test_the_power_fails_during_an_update(hass, entry, board, bridge, update):
    def restart(event):
        if event.data["new_state"].attributes.get("update_percentage") == 41:
            board.happens("restart")

    unsubscribe = async_track_state_change_event(hass, update, callback(restart))
    with pytest.raises(HomeAssistantError, match="doesn't answer on its USB port"):
        await install(hass, update)
    unsubscribe()
    await until(lambda: bridge()["online"] and hass.states.get(update).state == "on")
    await install(hass, update)
    assert usb(entry)["version"] == "1.3.0"


async def test_the_cable_comes_and_goes(hass, entry, board, bridge):
    board.unplug()
    await until(lambda: not bridge()["online"])
    await until(lambda: usb(entry)["state"] == "no_port")
    assert usb(entry)["mac"] == MAC
    assert bridge()["port"] is None
    board.plug_in()
    await until(lambda: bridge()["online"])
    assert usb(entry)["state"] == "connected"


# The second name is that of a bridge that was on Wi-Fi before
@pytest.mark.parametrize("name", ["USB bridge", "ESP-NOW Bridge"])
async def test_another_bridge_on_the_same_port(hass, entry, board, bridge, update, name):
    """A port can keep its name, such as in a container."""
    (subentry,) = entry.subentries.values()
    hass.config_entries.async_update_subentry(entry, subentry, title=f"{name} {MAC[-6:]}")
    old = er.async_get(hass).async_get(update).device_id
    board.happens("replace")
    await until(lambda: usb(entry)["mac"] == "348518999999")
    assert usb(entry)["title"] == f"{name} 999999"
    (subentry,) = entry.subentries.values()
    assert subentry.data == {"port": str(board.port)}

    def new_update():
        return er.async_get(hass).async_get_entity_id("update", DOMAIN, "348518999999")

    await until(new_update)
    assert not [e for e in er.async_get(hass).entities.values() if e.unique_id.startswith(MAC)]
    device = dr.async_get(hass).async_get(old)
    assert device is None or entry.entry_id not in device.config_entries
    await until(lambda: usb(entry)["state"] == "connected")

    # With a name from the user, only the address changes
    hass.config_entries.async_update_subentry(entry, subentry, title="Attic")
    board.unplug()
    board.plug_in()
    await until(lambda: usb(entry)["mac"] == MAC)
    assert usb(entry)["title"] == "Attic"


async def test_a_restart_of_the_bridge(hass, entry, board, bridge):
    seen = []
    await mqtt.async_subscribe(
        hass, "espnow2mqtt/bridge/availability", lambda msg: seen.append(msg.payload)
    )
    await until(lambda: seen == ["online"])
    board.happens("restart")
    await until(lambda: seen == ["online", "offline", "online"])


async def test_the_cable_brings_only_messages_of_a_bridge(hass, entry, bridge, monkeypatch):
    """What is on the port uses Home Assistant's login, so it must not get at everything."""
    (cable,) = entry.runtime_data.usb.async_all()
    calls = []
    for name in ("async_publish", "async_subscribe"):
        monkeypatch.setattr(cable._broker, name, lambda topic, *_, **__: calls.append(topic))
    allowed = [
        "espnow2mqtt/bridge/state",
        "homeassistant/device/espnow2mqtt_a10203040506/config",
        "statestream/light/desk/state",
    ]
    for topic in (
        *allowed,
        "zigbee2mqtt/door/set",
        "homeassistant/lock/door/config",
        "",
        "#",
        "espnow2mqtt/#",
        "espnow2mqtt/+/set/pairing_code",
    ):
        data = topic.encode()
        cable._on_message(usb_link.FromBridge.SUBSCRIBE, data)
        cable._on_message(
            usb_link.FromBridge.PUBLISH, b"\0" + len(data).to_bytes(2, "little") + data + b"ON"
        )
    assert calls == [topic for topic in allowed for _ in range(2)]
    # One subscription for all commands of a device, but no message
    calls.clear()
    for topic in (
        "espnow2mqtt/a10203040506/set/+",
        "espnow2mqtt/+/set/+",
        "espnow2mqtt/bridge/set/+",
        "espnow2mqtt/a10203040506/set/#",
        "espnow2mqtt/a10203040506/+",
    ):
        data = topic.encode()
        cable._on_message(usb_link.FromBridge.SUBSCRIBE, data)
        cable._on_message(
            usb_link.FromBridge.PUBLISH, b"\0" + len(data).to_bytes(2, "little") + data + b"ON"
        )
    assert calls == ["espnow2mqtt/a10203040506/set/+"]
    # Its last will is a message, too
    info = {**cable.info, "availability_topic": "zigbee2mqtt/bridge/state"}
    cable._on_message(usb_link.FromBridge.INFO, json.dumps(info).encode())
    assert cable.info["availability_topic"] == "espnow2mqtt/bridge/availability"


async def test_the_broker_comes_and_goes(hass, entry, broker, board, bridge):
    broker.stop()
    await until(lambda: usb(entry)["state"] == "no_broker")
    await broker.start()
    await until(lambda: usb(entry)["state"] == "connected")
    # The new broker is empty
    await until(lambda: bridge()["online"] and bridge()["mac"])


async def test_home_assistant_restarts(hass, entry, board, bridge):
    assert await hass.config_entries.async_reload(entry.entry_id)
    await until(lambda: usb(entry)["state"] == "connected" and bridge()["online"])


async def test_a_bridge_that_goes_says_offline(hass, entry, board, bridge):
    (subentry,) = entry.subentries.values()
    assert hass.config_entries.async_remove_subentry(entry, subentry.subentry_id)
    await until(lambda: not bridge()["online"])
    assert entry.runtime_data.snapshot()["usb"] == []
    # And the port is free again
    await until(lambda: entry.runtime_data.usb.async_get(MAC) is None)
    result = await choose(hass, entry, board.port)
    assert result["type"] is FlowResultType.CREATE_ENTRY


async def test_the_bridge_moves_to_another_port(hass, entry, board, bridge, tmp_path):
    (subentry,) = entry.subentries.values()
    where = {"source": SOURCE_RECONFIGURE, "subentry_id": subentry.subentry_id}
    result = await choose(hass, entry, board.port, **where)
    assert result["reason"] == "same_port"

    board.unplug()
    board.port = tmp_path / "usb-other-if00"
    board.plug_in()
    result = await choose(hass, entry, board.port, **where)
    assert result["reason"] == "moved"
    await until(lambda: bridge()["online"])
    assert usb(entry)["port"] == str(board.port)

    # Also if somebody adds it again instead
    board.unplug()
    board.port = tmp_path / "usb-third-if00"
    board.plug_in()
    result = await choose(hass, entry, board.port)
    assert result["reason"] == "moved"
    await until(lambda: usb(entry)["state"] == "connected")
    assert len(entry.subentries) == 1


def list_ports(monkeypatch, *ports):
    """Say which boards with USB built in are on which ports."""
    infos = [SimpleNamespace(device=str(port), serial_number=serial) for port, serial in ports]
    monkeypatch.setattr("serialx.list_serial_ports", lambda: infos)


SERIAL = "34:85:18:0D:0E:0F"  # of the USB port, which is the address in capital letters


async def test_the_port_gets_another_name(hass, entry, board, bridge, monkeypatch, tmp_path):
    first, second = board.port, tmp_path / "ttyACM1"
    board.unplug()
    await until(lambda: usb(entry)["state"] == "no_port")
    list_ports(
        monkeypatch,
        (tmp_path / "missing", SERIAL),  # a container lists all ports of the computer
        ("/dev/null", None),
        (second, SERIAL),
    )
    board.port = second
    board.plug_in()
    await until(lambda: usb(entry)["state"] == "connected" and bridge()["online"])
    assert usb(entry)["port"] == str(second)
    (subentry,) = entry.subentries.values()
    assert subentry.data == {"port": str(second)}
    assert subentry.unique_id == MAC

    # And back, with something else on the port that it had
    board.unplug()
    master, slave = os.openpty()
    try:
        second.symlink_to(os.ttyname(slave))
        monkeypatch.setattr(usb_bridge, "NO_ANSWER_AFTER", 0.3)
        list_ports(monkeypatch, (second, None), (first, SERIAL))
        board.port = first
        board.plug_in()
        await until(lambda: usb(entry)["port"] == str(first))
        await until(lambda: usb(entry)["state"] == "connected" and bridge()["online"])
    finally:
        os.close(master)
        os.close(slave)


async def test_a_board_with_two_ports(hass, entry, board, bridge, monkeypatch, tmp_path):
    """The bridge can use its serial chip, while a second cable is in the USB port of the chip."""
    monkeypatch.setattr(usb_bridge, "NO_ANSWER_AFTER", 0.3)
    master, slave = os.openpty()
    try:
        silent = os.ttyname(slave)
        list_ports(monkeypatch, (board.port, "0001"), (silent, SERIAL))
        opened = []
        open_port = usb_bridge.async_open_port

        async def spy(hass, port, protocol):
            opened.append(port)
            return await open_port(hass, port, protocol)

        monkeypatch.setattr(usb_bridge, "async_open_port", spy)
        first = str(board.port)
        board.unplug()
        await until(lambda: opened[-2:] == [silent, first])
        board.plug_in()
        await until(lambda: usb(entry)["state"] == "connected")
        assert usb(entry)["port"] == first
    finally:
        os.close(master)
        os.close(slave)


async def test_nothing_reads_the_port(hass, monkeypatch):
    """The questions don't pile up, and the port is free again soon."""
    monkeypatch.setattr(usb_bridge, "ASK_EVERY", 0)
    monkeypatch.setattr(usb_bridge, "TICK", 0.001)
    monkeypatch.setattr(usb_bridge, "WRITE_TIMEOUT", 0.1)
    assert await async_setup_component(hass, "usb", {})
    master, slave = os.openpty()
    cable = usb_bridge.UsbBridge(hass, os.ttyname(slave), lambda: None)
    cable.async_start()
    try:
        await until(lambda: cable._transport)
        cable._transport.write(bytes(100_000))
        await asyncio.sleep(0.1)  # until the port is full
        waiting = cable._transport.get_write_buffer_size()
        assert waiting > 0
        await asyncio.sleep(0.2)
        assert cable._transport.get_write_buffer_size() == waiting
        await cable.async_stop()
        again = usb_bridge.UsbBridge(hass, os.ttyname(slave), lambda: None)
        again.async_start()
        await until(lambda: again._transport)
        await again.async_stop()
    finally:
        await cable.async_stop()
        os.close(master)
        os.close(slave)


async def test_a_port_without_a_bridge(hass, entry, monkeypatch, tmp_path):
    monkeypatch.setattr(usb_bridge, "NO_ANSWER_AFTER", 0.3)
    result = await choose(hass, entry, tmp_path / "missing")
    assert result["errors"] == {"port": "no_port"}
    assert "missing" in result["description_placeholders"]["detail"]

    master, slave = os.openpty()
    try:
        result = await choose(hass, entry, os.ttyname(slave))
        assert result["errors"] == {"port": "no_bridge"}
        assert not entry.subentries
    finally:
        os.close(master)
        os.close(slave)


async def test_a_bridge_with_another_version(hass, entry, board, monkeypatch):
    monkeypatch.setattr(usb_link, "VERSION", 2)
    result = await choose(hass, entry, board.port)
    assert result["errors"] == {"port": "other_version"}


async def test_a_message_on_its_way_when_the_broker_goes(hass, entry, broker, board, bridge):
    device = "homeassistant/device/espnow2mqtt_020000000009/config"
    (port,) = entry.runtime_data.usb.async_all()
    seen = []
    await mqtt.async_subscribe(
        hass, "homeassistant/device/+/config", lambda m: seen.append(m.topic)
    )
    broker.stop()
    await until(lambda: usb(entry)["state"] == "no_broker")

    def publish(topic, *, retain):
        name = topic.encode()
        body = bytes([retain, len(name), 0]) + name + b"{}"
        port._on_message(usb_link.FromBridge.PUBLISH, body)

    publish(device, retain=True)
    publish(device.replace("09", "08"), retain=False)  # an old event must not come late
    await broker.start()
    await until(lambda: device in seen)
    await until(lambda: any("_bridge_" in topic for topic in seen))
    assert device.replace("09", "08") not in seen


async def test_the_broker_has_a_subscription_before_what_follows_it(hass, entry):
    """Somebody who answers what the bridge says reaches the bridge, as with a bridge on Wi-Fi.

    Home Assistant collects subscriptions for a moment before it sends them to the broker.
    """
    got = []
    said = []
    bridge = usb_broker.Broker(
        hass,
        "a/availability",
        on_connected=lambda: said.append("connected"),
        on_disconnected=lambda: said.append("disconnected"),
        on_message=lambda topic, payload: got.append((topic, payload)),
    )
    bridge.async_start()
    assert said == ["connected"]

    @callback
    def answer(msg):
        said.append(msg.payload)
        if msg.topic == "a/state":
            hass.async_create_task(mqtt.async_publish(hass, "a/set/light", "ON"))

    for topic in ("a/state", "a/availability"):
        await mqtt.async_subscribe(hass, topic, answer)
    # Something else in Home Assistant reads the same topic as text
    await mqtt.async_subscribe(hass, "a/set/light", lambda msg: None)
    await asyncio.sleep(1)

    bridge.async_subscribe("a/set/+")
    bridge.async_subscribe("a/set/light")
    bridge.async_say("online")
    bridge.async_publish("a/state", b"1", retain=False)
    await until(lambda: got)
    await asyncio.sleep(0.5)
    assert said == ["connected", "online", "1"]
    # Once, as a broker sends it to a connection with two subscriptions that it fits
    assert got == [("a/set/light", b"ON")]

    bridge.async_unsubscribe("a/set/light")
    bridge.async_unsubscribe("a/set/+")
    await mqtt.async_publish(hass, "a/set/light", "OFF")
    await bridge.async_stop("offline")
    await until(lambda: said[-1] == "offline")
    assert len(got) == 1
    # Nothing comes after the end
    bridge.async_publish("a/state", b"2", retain=False)
    await asyncio.sleep(0.2)
    assert said[-1] == "offline"


async def test_online_stays_from_a_home_assistant_that_ended_without_a_word(
    hass, entry, board, bridge, monkeypatch
):
    """The connection of Home Assistant has no last will for the bridge."""
    hub = entry.runtime_data
    board.unplug()
    await until(lambda: not bridge()["online"])
    await mqtt.async_publish(hass, "espnow2mqtt/bridge/availability", "online", 0, True)
    await until(lambda: bridge()["online"])
    hub._find_problems(dt_util.utcnow())
    await asyncio.sleep(0.5)
    assert bridge()["online"]  # the cable may be back in a moment

    # A bridge that is on Wi-Fi since then is heard of every minute
    monkeypatch.setattr(usb_bridges, "GONE_AFTER", 0)
    await mqtt.async_publish(hass, "espnow2mqtt/bridge/health", '{"uptime": 1}')
    await asyncio.sleep(0.5)
    hub._find_problems(dt_util.utcnow())
    await asyncio.sleep(0.5)
    assert bridge()["online"]

    monkeypatch.setattr(hub_module, "GONE_AFTER", 0)
    hub._find_problems(dt_util.utcnow())
    await until(lambda: not bridge()["online"])
