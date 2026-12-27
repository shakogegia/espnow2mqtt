"""A bridge that changes from Wi-Fi to its USB cable, with a stand-in for its firmware for Wi-Fi.

What it has on the cable afterwards is the bridge's real program, as in test_usb_bridge.py.
"""

import asyncio
import json
import os
from pathlib import Path
from types import SimpleNamespace
import tty

from homeassistant.config_entries import SOURCE_USER, ConfigFlow
from homeassistant.data_entry_flow import FlowResultType
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    mock_config_flow,
    mock_integration,
    mock_platform,
)

from custom_components.espnow2mqtt import improv, usb_bridge, usb_switch
from custom_components.espnow2mqtt.const import DOMAIN
from test_usb_bridge import (  # noqa: F401
    MAC,
    Board,
    broker,
    entry,
    expected_lingering_timers,
    fast,
    until,
    usb,
    website,
)

DEVICE_INFO = b"IMPROV\x01\x03\x02\x03\x00\xe6\n"  # as other programs ask, such as ESP Web Tools


def answer(*texts, command=3):
    """Return what a device says about itself, as ESPHome sends it."""
    listed = b"".join(bytes([len(t)]) + t.encode() for t in texts)
    body = bytes([command, len(listed)]) + listed
    frame = b"IMPROV\x01\x04" + bytes([len(body)]) + body
    return frame + bytes([sum(frame) % 256]) + b"\n"


INFO = answer("shakogegia.espnow2mqtt", "0.14.0", "ESP32-C3", "espnow2mqtt-0d0e0f")


class WifiBoard:
    """A port on which only the log comes out, until somebody asks with Improv."""

    def __init__(self, port, says=INFO):
        self.port = port
        self.says = says
        self.master, self.slave = os.openpty()
        tty.setraw(self.slave)
        port.symlink_to(os.ttyname(self.slave))
        self.heard = b""
        asyncio.get_running_loop().add_reader(self.master, self.read)

    def read(self):
        self.heard += os.read(self.master, 4096)
        while DEVICE_INFO in self.heard:
            self.heard = self.heard.split(DEVICE_INFO, 1)[1]
            for part in (b"[I][wifi:1]: IMPROV\x01 is on\r\n\x1b[0m", self.says[:20], self.says[20:]):
                os.write(self.master, part)

    def unplug(self):
        asyncio.get_running_loop().remove_reader(self.master)
        os.close(self.master)
        os.close(self.slave)
        self.port.unlink()


class Esphome:
    """The bridge in ESPHome's integration."""

    def __init__(self, action="use_usb_cable", mac="34:85:18:0d:0e:0f"):
        self.answer = SimpleNamespace(success=True, error_message="")
        self.installs = lambda: None
        self.entry = MockConfigEntry(domain="esphome", unique_id=mac, title="[Attic](x)")
        self.data = SimpleNamespace(
            available=True,
            device_info=SimpleNamespace(project_name="shakogegia.espnow2mqtt"),
            client=SimpleNamespace(noise_psk="key", execute_service=self.execute_service),
            services={1: SimpleNamespace(name=action)},
        )

    async def execute_service(self, action, data, *, return_response, timeout):
        assert (action.name, data) == ("use_usb_cable", {})
        if self.answer.success:
            self.installs()
        return self.answer

    async def add(self, hass):
        async def set_up(hass, entry):
            return True

        self.entry.add_to_hass(hass)
        self.entry.runtime_data = self.data
        mock_integration(
            hass, MockModule("esphome", async_setup_entry=set_up, async_unload_entry=set_up)
        )
        mock_platform(hass, "esphome.config_flow", None)
        with mock_config_flow("esphome", ConfigFlow):
            assert await hass.config_entries.async_setup(self.entry.entry_id)
        return self


@pytest.fixture(autouse=True)
def impatient(monkeypatch):
    monkeypatch.setattr(usb_bridge, "NO_ANSWER_AFTER", 0.3)
    monkeypatch.setattr(improv, "ASK_EVERY", 0.2)
    monkeypatch.setattr(improv, "ANSWER_TIMEOUT", 0.4)
    monkeypatch.setattr(usb_switch, "RETRY_AFTER", 0.05)


@pytest.fixture
async def wifi_board(tmp_path):
    board = WifiBoard(tmp_path / "usb-Espressif-if00")
    yield board
    if board.port.exists():
        board.unplug()


async def choose(hass, entry, port):
    flows = hass.config_entries.subentries
    form = await flows.async_init((entry.entry_id, "usb_bridge"), context={"source": SOURCE_USER})
    return await flows.async_configure(form["flow_id"], {"port": str(port)})


async def confirm(hass, form):
    """Go on, and wait for the end of the progress."""
    flows = hass.config_entries.subentries
    assert form["step_id"] == "switch"
    result = await flows.async_configure(form["flow_id"], {})
    assert result["type"] is FlowResultType.SHOW_PROGRESS
    async with asyncio.timeout(10):
        while result["type"] is FlowResultType.SHOW_PROGRESS:
            await asyncio.sleep(0.05)
            result = await flows.async_configure(form["flow_id"])
    while result["type"] is FlowResultType.SHOW_PROGRESS_DONE:
        result = await flows.async_configure(form["flow_id"])
    return result


async def test_a_bridge_changes_to_its_cable(hass, entry, wifi_board):
    esphome = await Esphome().add(hass)
    form = await choose(hass, entry, wifi_board.port)
    assert form["description_placeholders"]["name"] == "\\[Attic\\]\\(x\\)"

    usb_board = Board(wifi_board.port)

    def install():
        wifi_board.unplug()
        usb_board.plug_in()

    esphome.installs = install
    try:
        result = await confirm(hass, form)
        assert result["type"] is FlowResultType.CREATE_ENTRY
        await until(lambda: usb(entry)["state"] == "connected")
        # Only now it doesn't need its old entry any more
        await until(lambda: not hass.config_entries.async_entries("esphome"))
        (subentry,) = entry.subentries.values()
        assert subentry.unique_id == MAC
        assert dict(subentry.data) == {"port": str(usb_board.port)}
    finally:
        usb_board.unplug()


async def test_the_old_entry_stays_until_the_bridge_is_online(hass, entry, broker, wifi_board):
    esphome = await Esphome().add(hass)
    form = await choose(hass, entry, wifi_board.port)
    usb_board = Board(wifi_board.port)

    def install():
        broker.stop()
        wifi_board.unplug()
        usb_board.plug_in()

    esphome.installs = install
    try:
        result = await confirm(hass, form)
        assert result["type"] is FlowResultType.CREATE_ENTRY
        await until(lambda: usb(entry)["state"] == "no_broker")
        assert hass.config_entries.async_entries("esphome")
        # Also over a restart of Home Assistant
        assert await hass.config_entries.async_reload(entry.entry_id)
        await broker.start()
        await until(lambda: not hass.config_entries.async_entries("esphome"))
    finally:
        usb_board.unplug()


async def test_a_bridge_that_stays_on_wifi(hass, entry, wifi_board, monkeypatch):
    esphome = await Esphome().add(hass)
    esphome.answer = SimpleNamespace(success=False, error_message="No [download](x)")
    form = await choose(hass, entry, wifi_board.port)
    result = await confirm(hass, form)
    assert result["errors"] == {"base": "refused"}
    assert result["description_placeholders"]["detail"] == "No \\[download\\]\\(x\\)"

    def broken():
        raise RuntimeError

    esphome.answer.success = True
    esphome.installs = broken
    result = await confirm(hass, result)
    assert result["errors"] == {"base": "unknown"}
    esphome.installs = lambda: None

    # It says yes, but never comes
    monkeypatch.setattr(usb_switch, "SWITCH_TIMEOUT", 0.5)
    result = await confirm(hass, result)
    assert result["errors"] == {"base": "not_switched"}
    assert not entry.subentries
    assert hass.config_entries.async_entries("esphome")


async def test_a_bridge_that_can_not_switch(hass, entry, wifi_board):
    result = await choose(hass, entry, wifi_board.port)
    assert result["errors"] == {"port": "wifi_bridge"}, result["description_placeholders"]
    another = await Esphome(mac="34:85:18:00:00:01").add(hass)
    result = await choose(hass, entry, wifi_board.port)
    assert result["errors"] == {"port": "wifi_bridge"}, result["description_placeholders"]
    await hass.config_entries.async_remove(another.entry.entry_id)
    await Esphome(action="set_led").add(hass)
    result = await choose(hass, entry, wifi_board.port)
    assert result["errors"] == {"port": "wifi_bridge_old"}


@pytest.mark.parametrize(
    "says",
    [
        answer("shakogegia.espnow2mqtt-sensor", "0.14.0", "ESP32-C3", "sensor-0d0e0f"),
        answer("shakogegia.espnow2mqtt", "0.14.0", "ESP32-C3"),
        answer("ESPHome", "2026.12.2", "ESP32-C3", "x", command=2),
        INFO[:-2] + b"\0\n",
        b"",
    ],
)
async def test_something_else_on_the_port(hass, entry, wifi_board, says):
    await Esphome().add(hass)
    wifi_board.says = says
    result = await choose(hass, entry, wifi_board.port)
    assert result["errors"] == {"port": "no_bridge"}


def test_every_error_has_its_text():
    file = Path(usb_switch.__file__).parent / "translations" / "en.json"
    texts = json.loads(file.read_text())["config_subentries"]["usb_bridge"]["error"]
    assert {
        "wifi_bridge", "wifi_bridge_old", "not_switched", "refused", "no_answer", "no_connection",
        "unknown",
    } <= set(texts)  # fmt: skip
