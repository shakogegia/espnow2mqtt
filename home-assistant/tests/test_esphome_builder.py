"""New firmware that ESPHome's own app builds, for the button on the page of a device."""

import asyncio
from importlib import import_module
import json
from pathlib import Path
import sys
from types import ModuleType

from aiohttp import web
from homeassistant import components
import pytest
from pytest_homeassistant_custom_component.common import async_fire_mqtt_message

from custom_components.espnow2mqtt import esphome_builder
from custom_components.espnow2mqtt.diagnostics import async_get_config_entry_diagnostics
from custom_components.espnow2mqtt.esphome_builder import percent_of

# pytest finds the fixtures of the other files by their names here
from test_integration import (  # noqa: F401
    BRIDGE,
    MAC,
    device,
    entry,
    expected_lingering_timers,
    fast,
    messages,
    ready,
    send,
    ws,
)
from test_updates import broker, make_image, public_key  # noqa: F401

FAILED = "\\033[1;31mPlatform not found: 'sensor.nothing'\\033[0m\n"


class ESPHome:
    """Answers as the ESPHome Device Builder does, on the ways that Home Assistant uses."""

    def __init__(self, image):
        self.image = image
        self.devices = {}  # the YAML file to its config, or None if ESPHome can't read it
        self.built = []
        self.succeeds = True
        self.needs_login = False
        self.files = ["firmware.ota.bin"]
        self.go_on = asyncio.Event()
        self.go_on.set()

    def add(self, name, updates=None, uses=("esp32", "espnow2mqtt_device"), title=""):
        config = {"espnow2mqtt_device": {"updates": updates}} if updates else {"wifi": {}}
        self.devices[f"{name}.yaml"] = {
            "config": config,
            "device": {
                "name": name,
                "friendly_name": title or name,
                "configuration": f"{name}.yaml",
                "current_version": "2026.12.2",
                "loaded_integrations": list(uses),
            },
        }

    async def list(self, _):
        devices = [device["device"] for device in self.devices.values()]
        return web.json_response({"configured": devices, "importable": []})

    async def config(self, request):
        config = self.devices[request.query["configuration"]]["config"]
        return web.Response(status=422) if config is None else web.json_response(config)

    async def compile(self, request):
        client = web.WebSocketResponse()
        await client.prepare(request)
        self.built.append((await client.receive_json())["configuration"])
        for line in ("INFO Compiling app...\n", "[2/40] Building a\n", "[1/9] Building boot\n"):
            await client.send_json({"event": "line", "data": line})
        await self.go_on.wait()
        if self.succeeds:
            await client.send_json({"event": "line", "data": "[40/40] Generating the binary\n"})
        else:
            await client.send_json({"event": "line", "data": FAILED})
        await client.send_json({"event": "exit", "code": 0 if self.succeeds else 1})
        return client

    async def page(self, request):
        client = web.WebSocketResponse()
        await client.prepare(request)
        await client.send_json({"server_version": "1.30.2", "requires_auth": self.needs_login})
        async for message in client:
            command = message.json()
            assert command["command"] == "firmware/download_token"
            file = command["args"]["file"]
            assert file in ("firmware.ota.bin", "firmware.bin")
            assert command["args"]["configuration"] == self.built[-1]
            await client.send_json({"event": "devices_changed"})
            answer = {"message_id": command["message_id"]}
            if file in self.files:
                answer["result"] = {"token": "once", "filename": file}
            else:
                answer |= {"error_code": "not_found", "details": "Binary not found"}
            await client.send_json(answer)
        return client

    async def download(self, request):
        assert request.query["token"] == "once"
        return web.Response(body=self.image)


@pytest.fixture
def dashboard(monkeypatch):
    """The part of ESPHome's integration that knows its app.

    The whole integration needs the packages of the voice assistant, too.
    """
    name = "homeassistant.components.esphome"
    package = ModuleType(name)
    package.__path__ = [str(Path(components.__file__).parent / "esphome")]
    for part in ("", ".const", ".coordinator", ".dashboard"):
        monkeypatch.delitem(sys.modules, name + part, raising=False)
    monkeypatch.setitem(sys.modules, name, package)
    yield import_module(f"{name}.dashboard")
    for part in (".const", ".coordinator", ".dashboard"):
        sys.modules.pop(name + part, None)


@pytest.fixture
async def esphome(hass, dashboard, public_key, broker, aiohttp_server, socket_enabled):
    esphome = ESPHome(make_image(public_key))
    app = web.Application()
    app.router.add_get("/devices", esphome.list)
    app.router.add_get("/json-config", esphome.config)
    app.router.add_get("/compile", esphome.compile)
    app.router.add_get("/ws", esphome.page)
    app.router.add_get("/api/firmware/download", esphome.download)
    server = await aiohttp_server(app)
    esphome.server = server
    esphome.add("kitchen", uses=("esp32", "wifi"))
    esphome.add("garden-sensor", {"public_key": public_key})
    await dashboard.async_set_dashboard_info(hass, "esphome", str(server.host), server.port)
    return esphome


@pytest.fixture
async def build(hass, ws, entry, esphome):
    async def build():
        answer = await ws("build", mac=MAC)
        assert answer["success"], answer
        async with asyncio.timeout(5):
            while (state := state_of(entry)) and state["running"]:
                await asyncio.sleep(0.01)
        return state and state["error"]

    return build


def state_of(entry):
    return entry.runtime_data.snapshot()["devices"][0]["build"]


async def test_a_build_goes_to_the_device(hass, ws, entry, esphome, broker, build):
    assert entry.runtime_data.snapshot()["has_esphome"]
    assert state_of(entry) is None
    esphome.go_on.clear()
    assert (await ws("build", mac=MAC))["success"]
    async with asyncio.timeout(5):
        while state_of(entry)["percent"] is None:
            await asyncio.sleep(0.01)
    assert state_of(entry) == {
        "file": "garden-sensor.yaml", "percent": 5, "sending": False, "running": True, "error": "",
    }  # fmt: skip
    again = await ws("build", mac=MAC)
    assert again["error"]["translation_key"] == "build_running"

    esphome.go_on.set()
    async with asyncio.timeout(5):
        while state_of(entry):
            await asyncio.sleep(0.01)
    assert esphome.built == ["garden-sensor.yaml"]
    assert broker.installs == ["INSTALL"]
    blocks = [v for k, v in sorted(broker.kept.items()) if k.count("/") == 4]
    assert b"".join(blocks) == esphome.image


async def test_devices_with_the_same_firmware_need_one_build(
    hass, ws, entry, esphome, broker, mqtt_mock, public_key, send, build
):
    second = "a10203040507"
    hub = entry.runtime_data
    config = {
        "device": {"name": "Second", "model": "ESP32-C3"},
        "availability_topic": f"{BRIDGE}/availability",
        "components": {"level": {"platform": "sensor", "unique_id": "second_level"}},
    }
    await send(topic=f"homeassistant/device/espnow2mqtt_{second}/config", payload=config)
    status = {"title": "garden_sensor", "installed_version": "1.2.0 (build 4)"}
    await send(topic=f"espnow2mqtt/{second}/update", payload=status)

    def builds():
        return {d["mac"]: d["build"] for d in hub.snapshot()["devices"] if d["build"]}

    async def finish():
        async with asyncio.timeout(5):
            while any(state["running"] for state in builds().values()):
                await asyncio.sleep(0.01)

    esphome.go_on.clear()
    for mac in (MAC, second):
        assert (await ws("build", mac=mac))["success"]
    async with asyncio.timeout(5):
        while not esphome.built:
            await asyncio.sleep(0.01)
    esphome.go_on.set()

    # The bridge offers it to the second one, too
    async def publish(topic, payload, *args, **more):
        await broker.publish(topic, payload, *args, **more)
        if topic == "espnow2mqtt/firmware/garden_sensor" and payload:
            offer = json.dumps({**status, "latest_version": "1.3.0 (build 5)"})
            async_fire_mqtt_message(hass, f"espnow2mqtt/{second}/update", offer)

    mqtt_mock.async_publish.side_effect = publish
    await finish()
    assert builds() == {}
    assert esphome.built == ["garden-sensor.yaml"]
    assert broker.installs == ["INSTALL", "INSTALL"]

    # A build from before the request doesn't count
    esphome.image = make_image(public_key, build=6)
    assert await build() is None
    assert len(esphome.built) == 2


async def test_the_product_in_the_yaml_counts(entry, esphome, build, public_key):
    title = entry.runtime_data.snapshot()["devices"][0]["name"]
    esphome.devices.clear()
    updates = {"public_key": public_key, "product": "garden_sensor"}
    esphome.add("garden-sensor", {"public_key": public_key, "product": "something_else"})
    esphome.add("window-1", updates, title="Window 1")
    esphome.add("window-2", updates, title=title)
    assert await build() is None
    assert esphome.built == ["window-2.yaml"]  # it also has the name of the device


async def test_a_device_that_is_not_in_esphome(esphome, build):
    del esphome.devices["garden-sensor.yaml"]
    esphome.add("garden_sensor", uses=("esp32", "wifi"))
    assert "No device in ESPHome has the product garden_sensor" in await build()
    assert esphome.built == []


async def test_what_would_fail_later_fails_before_the_build(esphome, build, public_key):
    esphome.add("garden-sensor", {"public_key": "another"})
    assert "another public key" in await build()
    esphome.add("garden-sensor", {"version": "1"})
    assert "Add 'updates' with the public key" in await build()
    esphome.needs_login = True
    assert "asks for a password" in await build()
    assert esphome.built == []


async def test_a_failed_build_can_be_tried_again(hass, entry, esphome, build, broker, caplog):
    esphome.succeeds = False
    esphome.devices["garden-sensor.yaml"]["config"] = None
    assert "couldn't build garden-sensor.yaml" in await build()
    assert "\nPlatform not found: 'sensor.nothing'" in caplog.text
    assert broker.installs == []
    diagnostics = await async_get_config_entry_diagnostics(hass, entry)
    assert diagnostics["devices"][0]["build"]["running"] is False
    assert "garden-sensor" not in str(diagnostics)
    esphome.succeeds = True
    assert await build() is None
    assert broker.installs == ["INSTALL"]


async def test_esphome_without_the_file_or_without_an_answer(esphome, build, entry):
    esphome.files = []
    assert "didn't give the file" in await build()
    esphome.files = ["firmware.bin"]  # as older versions for an ESP8266
    esphome.image = b"not a firmware"
    assert "not a firmware for an ESP32" in await build()
    await esphome.server.close()
    assert "doesn't answer" in await build()


async def test_a_device_that_takes_no_firmware_starts_no_build(ws, entry, esphome, broker, hass):
    broker.say(in_progress=True)
    await hass.async_block_till_done()
    answer = await ws("build", mac=MAC)
    assert answer["error"]["translation_key"] == "update_running"
    assert state_of(entry) is None


async def test_without_esphome(ws, entry, broker, public_key):
    assert not entry.runtime_data.snapshot()["has_esphome"]


def test_the_percent_of_a_line():
    assert percent_of("[869/871] cd build", 0) == (99, 871)
    assert percent_of("[3/90] Building bootloader", 871) is None
    assert percent_of("[0/0] nothing", 0) is None
    assert percent_of("Compiling .pio/build/main.cpp.o", 0) is None


def test_the_end_of_the_output_has_no_colors():
    lines = [f"{i}\n" for i in range(99)] + ["\r", "\x1b[31mbad\x1b[0m\n", FAILED]
    text = esphome_builder._last_lines(lines).split("\n")
    assert text[-2:] == ["bad", "Platform not found: 'sensor.nothing'"]
    assert len(text) == esphome_builder.LAST_LINES
