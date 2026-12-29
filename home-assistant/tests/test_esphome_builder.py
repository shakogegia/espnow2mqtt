"""New firmware that ESPHome's own app builds, for the button on the page of a device."""

import asyncio
import json
from pathlib import Path

from aiohttp import web
from homeassistant.components import hassio
import pytest
from pytest_homeassistant_custom_component.common import async_fire_mqtt_message

from custom_components.espnow2mqtt import esphome_builder, installs
from custom_components.espnow2mqtt.const import WATCHERS
from custom_components.espnow2mqtt.diagnostics import async_get_config_entry_diagnostics
from custom_components.espnow2mqtt.esphome_builder import percent_of
from custom_components.espnow2mqtt.firmware import find_updates

# pytest finds the fixtures of the other files by their names here
from test_integration import (  # noqa: F401
    BRIDGE,
    MAC,
    device,
    entry,
    fast,
    later,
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
        self.asked = 0  # for the list of devices
        self.downloads = 0
        self.succeeds = True
        self.password = None
        self.logins = 0
        self.files = ["firmware.ota.bin"]
        self.breaks = False  # in the middle of a build
        self.fetched = []  # the YAML that it got to check, and for which file
        self.next_image = None  # what the next build makes, if not the same again
        self.new_image = None  # the same with the newest code
        self.created = {}  # the name of a new file to what it has in it
        self.refuses = None  # the reason, if it takes no new device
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
                "has_pending_changes": False,
                "expected_config_hash": "11111111",
            },
        }

    def check(self, request):
        if (
            self.password
            and request.headers.get("Authorization") != f"Bearer {self.password}-token"
        ):
            raise web.HTTPUnauthorized

    def app(self):
        app = web.Application()
        app.router.add_get("/devices", self.list)
        app.router.add_get("/json-config", self.config)
        app.router.add_get("/compile", self.compile)
        app.router.add_get("/ws", self.page)
        app.router.add_get("/api/firmware/download", lambda request: self.download(request))
        return app

    async def list(self, request):
        self.check(request)
        self.asked += 1
        devices = [device["device"] for device in self.devices.values()]
        return web.json_response({"configured": devices, "importable": []})

    async def config(self, request):
        self.check(request)
        config = self.devices[request.query["configuration"]]["config"]
        return web.Response(status=422) if config is None else web.json_response(config)

    async def compile(self, request):
        self.check(request)
        client = web.WebSocketResponse()
        await client.prepare(request)
        self.built.append((await client.receive_json())["configuration"])
        for line in ("INFO Compiling app...\n", "[2/40] Building a\n", "[1/9] Building boot\n"):
            await client.send_json({"event": "line", "data": line})
        await self.go_on.wait()
        if self.breaks:
            return client
        self.image = self.next_image or self.image
        if self.succeeds:
            await client.send_json({"event": "line", "data": "[40/40] Generating the binary\n"})
        else:
            await client.send_json({"event": "line", "data": FAILED})
        await client.send_json({"event": "exit", "code": 0 if self.succeeds else 1})
        return client

    async def page(self, request):
        client = web.WebSocketResponse()
        await client.prepare(request)
        header = request.headers.get("Authorization")
        locked = bool(self.password) and header != f"Bearer {self.password}-token"
        await client.send_json({"server_version": "1.30.2", "requires_auth": locked})
        async for message in client:
            command = message.json()
            if locked:
                assert command["command"] == "auth/login"
                answer = {"message_id": command["message_id"]}
                if locked := command["args"] != {"username": "me", "password": self.password}:
                    answer |= {"error_code": "not_authenticated", "details": "Invalid credentials"}
                else:
                    answer["result"] = {"token": f"{self.password}-token", "expires_at": 1}
                    self.logins += 1
                await client.send_json(answer)
                continue
            if command["command"] == "devices/create":
                await client.send_json(self.create(command))
                continue
            if command["command"] == "editor/validate_yaml":
                await client.send_json(self.validate(command))
                continue
            assert command["command"] == "firmware/download_token"
            file = command["args"]["file"]
            assert file in ("firmware.ota.bin", "firmware.bin")
            assert command["args"]["configuration"] in self.devices
            await client.send_json({"event": "devices_changed"})
            answer = {"message_id": command["message_id"]}
            if file in self.files:
                answer["result"] = {"token": "once", "filename": file}
            else:
                answer |= {"error_code": "not_found", "details": "Binary not found"}
            await client.send_json(answer)
        return client

    def validate(self, command):
        answer = {"message_id": command["message_id"]}
        if self.new_image is None:
            return answer | {"error_code": "invalid_command", "details": "Unknown command"}
        self.fetched.append((command["args"]["configuration"], command["args"]["content"]))
        self.next_image = self.new_image
        errors = [{"message": "Platform missing"}]
        return answer | {"result": {"yaml_errors": [], "validation_errors": errors}}

    def create(self, command):
        name, answer = command["args"]["name"], {"message_id": command["message_id"]}
        file = f"{name}.yaml"
        if self.refuses or file in self.devices:
            return answer | {"error_code": self.refuses or "already_exists", "details": "No"}
        assert "overwrite" not in command["args"]
        self.add(name, title=command["args"]["friendly_name"])
        self.created[file] = command["args"]["file_content"]
        return answer | {"result": {"configuration": file, "warning": None}}

    async def download(self, request):
        assert request.query["token"] == "once"
        self.downloads += 1
        return web.Response(body=self.image)


@pytest.fixture
def apps(monkeypatch):
    """What the Supervisor says about the apps of Home Assistant, by their names."""
    apps = {
        "core_mosquitto": {"state": "started", "ingress_port": None, "host_network": False},
        "5c53de3b_esphome-dev": None,  # the Supervisor knows nothing about it yet
    }
    monkeypatch.setattr(esphome_builder, "is_hassio", lambda hass: True)
    monkeypatch.setattr(hassio, "get_addons_info", lambda hass: apps)
    return apps


@pytest.fixture
async def elsewhere(public_key, broker, aiohttp_server, socket_enabled):
    """An ESPHome that Home Assistant doesn't know."""
    esphome = ESPHome(make_image(public_key))
    server = await aiohttp_server(esphome.app())
    esphome.server = server
    esphome.add("kitchen", uses=("esp32", "wifi"))
    esphome.add("garden-sensor", {"public_key": public_key})
    esphome.url = f"http://{server.host}:{server.port}"
    return esphome


@pytest.fixture
async def esphome(apps, elsewhere):
    """ESPHome as an app of Home Assistant."""
    apps["esphome"] = {
        "state": "started",
        "ingress_port": elsewhere.server.port,
        "host_network": True,
        "ip_address": "192.0.2.7",  # where it takes only the Supervisor
    }
    return elsewhere


@pytest.fixture
async def build(hass, ws, entry):
    async def build(**more):
        answer = await ws("build", mac=MAC, **more)
        assert answer["success"], answer
        async with asyncio.timeout(5):
            while (state := state_of(entry)) and state["running"]:
                await asyncio.sleep(0)  # the clock can stand still
        return state and state["error"]

    return build


def state_of(entry):
    return entry.runtime_data.snapshot()["devices"][0]["build"]


async def test_a_build_runs_until_the_installation_starts(
    hass, ws, entry, esphome, broker, monkeypatch
):
    monkeypatch.setattr(installs, "START_TIMEOUT", 5)
    assert (await ws("build", mac=MAC))["success"]
    async with asyncio.timeout(5):
        while not broker.installs:
            await asyncio.sleep(0.01)
    await asyncio.sleep(0.1)
    # Without this, the page would ask a person to install it
    assert state_of(entry)["running"]
    broker.say(latest="1.3.0 (build 5)", in_progress=True)
    async with asyncio.timeout(2):
        while state_of(entry):
            await asyncio.sleep(0.01)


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


@pytest.fixture
async def old(hass, esphome, send, messages, public_key, entry):
    """A device with espnow2mqtt 0.20.0, and an ESPHome that still has the code of that one."""
    topic, config = messages["device"][0]
    config = json.loads(config)
    about = {**config["device"], "sw_version": "espnow2mqtt 0.20.0"}
    await send(topic=topic, payload={**config, "device": about})
    assert device(entry)["library"] == "0.20.0"

    def source(ref="main", refresh="1d", **more):
        repo = {"type": "git", "url": "https://github.com/shakogegia/espnow2mqtt.git", "ref": ref}
        part = {"source": repo, "components": ["espnow2mqtt_device"], "refresh": refresh, **more}
        other = {"source": {"type": "local", "path": "parts"}, "components": "all"}
        config = esphome.devices["garden-sensor.yaml"]["config"]
        config["external_components"] = [other, part]
        return part

    esphome.source = source
    source()
    esphome.image = with_versions(public_key, "0.20.0", build=4)  # as on the device
    esphome.next_image = with_versions(public_key, "0.20.0")
    esphome.new_image = with_versions(public_key, "0.21.0")
    return esphome


def with_versions(public_key, version, **more):
    return make_image(public_key, **more) + f"\0{version}\0002026.12.2\0".encode()


async def test_an_update_gets_the_newest_code_first(old, build, broker):
    """ESPHome uses its copy of the code for a day, unless the YAML says "refresh: 0s"."""
    assert await build(version="0.21.0") is None
    file, text = old.fetched[0]
    assert file == "espnow2mqtt.yaml"  # one for all devices
    part = {**old.source(), "refresh": "0s"}
    assert json.loads(text)["external_components"] == [part]
    assert broker.installs == ["INSTALL"]
    blocks = [v for k, v in sorted(broker.kept.items()) if k.count("/") == 4]
    assert b"".join(blocks) == old.new_image

    # Not when it does that by itself, or when somebody wants the YAML as it is
    old.source(refresh="0s")
    assert await build(version="0.21.0") is None
    old.source()
    assert await build() is None
    assert len(old.fetched) == 1
    assert len(broker.installs) == 3


async def test_the_same_version_again_is_not_installed(old, build, broker, caplog):
    old.new_image = None  # an ESPHome that can't get it on request
    error = await build(version="0.21.0")
    assert "ESPHome built espnow2mqtt 0.20.0 again" in error
    assert "In garden-sensor.yaml, set the source" in error
    assert "didn't get the newest code for garden-sensor.yaml" in caplog.text
    assert broker.installs == []
    assert await build() is None  # on purpose
    assert broker.installs == ["INSTALL"]


async def test_the_same_version_again_is_no_change_for_the_device(
    hass, old, build, broker, changed_file, public_key, entry
):
    """ESPHome has a newer build then, but "Update" must not install it the next time."""
    hass.data[WATCHERS] = {"somebody"}
    yaml = old.devices["garden-sensor.yaml"]["device"]
    old.new_image = None
    assert await changed_file() is None
    for number in (5, 6):
        old.next_image = with_versions(public_key, "0.20.0", build=number)
        assert "ESPHome built espnow2mqtt 0.20.0 again" in await build(version="0.21.0")
        yaml["expected_config_hash"] = str(number)  # so its last build is read again
        assert await changed_file() is None
        assert up_to_date(entry)
    assert broker.installs == []
    yaml["has_pending_changes"] = True
    assert await changed_file() == "garden-sensor.yaml"


async def test_a_build_with_nothing_new_counts_for_each_device_of_a_product(
    hass, entry, old, changed_file, public_key
):
    """Each device lets ESPHome build again, and only the last build is there."""
    hass.data[WATCHERS] = {"somebody"}
    changes, yaml = entry.runtime_data.installs.changes, old.devices["garden-sensor.yaml"]
    for build, number in ((4, 5), (3, 6)):
        old.image = make_image(public_key, build=number)
        changes.has_nothing_new(find_updates(old.image), build)
    yaml["device"]["expected_config_hash"] = "22222222"
    assert await changed_file() is None
    old.image = make_image(public_key, build=7)  # by somebody in ESPHome
    yaml["device"]["expected_config_hash"] = "33333333"
    assert await changed_file() == "garden-sensor.yaml"


async def test_a_config_with_a_fixed_version_is_not_built(old, build, broker):
    old.source(ref="v0.20.0")
    error = await build(version="0.21.0")
    assert "garden-sensor.yaml always uses v0.20.0 of espnow2mqtt" in error
    assert old.built == []
    old.source(ref="v0.21.0")
    assert await build(version="0.22.0") is None  # newer, but not the newest
    assert old.built == ["garden-sensor.yaml"]


@pytest.mark.parametrize("edited", [True, False])
async def test_changes_in_the_yaml_are_installed_with_any_version(
    old, build, broker, entry, public_key, edited
):
    """Also those that the page doesn't show yet, and that ESPHome has built already."""
    old.devices["garden-sensor.yaml"]["device"]["has_pending_changes"] = edited
    if not edited:
        old.image = old.next_image
    old.source(ref="v0.20.0")
    old.new_image = old.next_image
    assert entry.runtime_data.snapshot()["devices"][0]["changed_file"] is None
    assert await build(version="0.21.0") is None
    assert broker.installs == ["INSTALL"]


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
    esphome.password = "secret"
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
    assert "can't reach ESPHome" in await build()


async def test_esphome_stops_during_a_build(esphome, build):
    esphome.breaks = True
    assert "can't reach ESPHome" in await build()


async def test_a_device_that_takes_no_firmware_starts_no_build(ws, entry, esphome, broker, hass):
    broker.say(in_progress=True)
    await hass.async_block_till_done()
    answer = await ws("build", mac=MAC)
    assert answer["error"]["translation_key"] == "update_running"
    assert state_of(entry) is None


async def test_without_esphome(ws, entry, broker, public_key):
    assert not entry.runtime_data.snapshot()["has_esphome"]
    assert entry.runtime_data.snapshot()["esphome_page"] is None
    answer = await ws("create_in_esphome", name="Porch", chip="esp32")
    assert answer["error"]["translation_key"] == "esphome_away"


async def test_only_an_app_that_runs(entry, esphome, apps):
    apps["esphome"]["state"] = "stopped"
    assert not entry.runtime_data.snapshot()["has_esphome"]
    # Its beta version runs in place of it, and in its own network
    apps["5c53de3b_esphome-beta"] = {
        "state": "started",
        "ingress_port": 8099,
        "host_network": False,
        "ip_address": "192.0.2.7",
    }
    assert entry.runtime_data.snapshot()["esphome_page"] == "/app/5c53de3b_esphome-beta"
    assert entry.runtime_data.installs.builder.get_esphome().url == "http://192.0.2.7:8099"
    # Not what only has a name like it
    apps["5c53de3b_esphome-beta"]["state"] = "stopped"
    apps["a0d7b954_esphome-proxy"] = {"state": "started", "ingress_port": 8099}
    assert not entry.runtime_data.snapshot()["has_esphome"]


async def test_before_the_supervisor_is_ready(entry, esphome, monkeypatch):
    def not_ready(hass):
        raise hassio.HassioNotReadyError

    monkeypatch.setattr(hassio, "get_addons_info", not_ready)
    assert not entry.runtime_data.snapshot()["has_esphome"]


async def test_a_new_device_in_esphome(ws, entry, esphome, public_key):
    assert entry.runtime_data.snapshot()["esphome_page"] == "/app/esphome"
    answer = await ws("create_in_esphome", name=' Küche: "Fenster" ', chip="esp32c3")
    assert answer["result"] == {"file": "kuche-fenster.yaml"}
    text = esphome.created["kuche-fenster.yaml"]
    assert "  name: kuche-fenster\n" in text
    assert '  friendly_name: "Küche: \\"Fenster\\""\n' in text
    assert "  variant: esp32c3\n" in text
    assert f'    public_key: "{public_key}"\n' in text
    assert "number: GPIO9\n" in text

    # An update of this chip has a risk, which is for its owner to decide
    assert (await ws("create_in_esphome", name="Porch", chip="esp8266"))["success"]
    assert "public_key" not in esphome.created["porch.yaml"]

    for name, chip in (("Porch", "esp32"), ("Garden sensor", "esp32")):  # one was there before
        answer = await ws("create_in_esphome", name=name, chip=chip)
        assert answer["error"]["translation_key"] == "already_in_esphome"
        assert "porch.yaml" in answer["error"]["message"] or name != "Porch"
    assert len(esphome.created) == 2

    for name in ("", "!!!", "a\nb"):
        answer = await ws("create_in_esphome", name=name, chip="esp32")
        assert answer["error"]["translation_key"] == "no_device_name"
    assert not (await ws("create_in_esphome", name="Attic", chip="esp32h2"))["success"]
    esphome.refuses = "invalid_args"
    answer = await ws("create_in_esphome", name="Attic", chip="esp32")
    assert answer["error"]["translation_key"] == "not_created_in_esphome"


async def test_a_new_device_from_an_example(
    ws, entry, esphome, public_key, aiohttp_server, monkeypatch
):
    asked, folder = [], Path(__file__).parents[2] / "examples/esphome"

    async def github(request):
        asked.append(request.path)
        name = request.match_info["name"]
        if name == "button.yaml":
            return web.Response(text="404: Not Found", status=404)
        text = "Changed\n" if name == "leak.yaml" else (folder / name).read_text()
        return web.Response(text=text)

    app = web.Application()
    app.router.add_get("/{version}/examples/esphome/{name}", github)
    server = await aiohttp_server(app)
    url = f"http://{server.host}:{server.port}"
    monkeypatch.setattr(esphome_builder, "EXAMPLES_URL", url)

    answer = await ws("create_in_esphome", name="Hall door", chip="esp32c3", example="battery")
    assert answer["result"] == {"file": "hall-door.yaml"}
    text = esphome.created["hall-door.yaml"]
    assert text.startswith("# A device on a battery.")
    for part in ("  name: hall-door\n", '  friendly_name: "Hall door"\n', "  variant: esp32c3\n"):
        assert part in text
    updates = (
        f'  updates:  # installs new versions without a cable\n    public_key: "{public_key}"\n'
    )
    assert f"espnow2mqtt_device:\n{updates}" in text
    # The one that fits this version
    assert asked == [f"/v{entry.runtime_data.snapshot()['version']}/examples/esphome/battery.yaml"]

    # There are no examples for these chips
    answer = await ws("create_in_esphome", name="Shed", chip="esp32s31", example="battery")
    assert answer["success"]
    assert "internal_temperature" in esphome.created["shed.yaml"]
    answer = await ws("create_in_esphome", name="Porch", chip="esp8266", example="battery")
    assert answer["success"]
    assert "platform: uptime" in esphome.created["porch.yaml"]

    for example in ("button", "leak"):  # it is gone, or something else
        answer = await ws("create_in_esphome", name="Attic", chip="esp32", example=example)
        assert answer["error"]["translation_key"] == "no_example"
    assert not (await ws("create_in_esphome", name="Attic", chip="esp32", example="../x"))[
        "success"
    ]
    assert "attic.yaml" not in esphome.created


async def test_a_long_name_fits_esphome(ws, entry, esphome):
    answer = await ws("create_in_esphome", name="The sensor that is behind the b arn", chip="esp32")
    assert answer["result"] == {"file": "the-sensor-that-is-behind-the-b.yaml"}


@pytest.fixture
def changed_file(hass, entry, later):
    async def answered():
        while entry.runtime_data.installs._asks_esphome:
            await asyncio.sleep(0)  # the clock stands still

    async def changed_file():
        """Return what the page shows after the next look at ESPHome."""
        await answered()
        await later(seconds=31)
        await answered()
        return entry.runtime_data.snapshot()["devices"][0]["changed_file"]

    return changed_file


def esphome_file(entry):
    return entry.runtime_data.snapshot()["devices"][0]["esphome_file"]


def up_to_date(entry):
    return entry.runtime_data.snapshot()["devices"][0]["up_to_date"]


async def test_the_page_says_what_has_changed_in_esphome(
    hass, entry, esphome, broker, public_key, changed_file
):
    yaml = esphome.devices["garden-sensor.yaml"]["device"]
    esphome.image = make_image(public_key, build=4)  # as on the device
    asked = esphome.asked
    assert await changed_file() is None
    assert esphome.asked == asked  # nobody has the page open
    assert not up_to_date(entry)
    assert esphome_file(entry) is None

    hass.data[WATCHERS] = {"somebody"}
    assert await changed_file() is None
    assert await changed_file() is None
    assert esphome.asked >= asked + 2
    assert esphome.downloads == 1
    assert up_to_date(entry)
    assert esphome_file(entry) == "garden-sensor.yaml"
    assert "garden-sensor" not in str(await async_get_config_entry_diagnostics(hass, entry))

    # An edit, and then a build that nobody installs
    yaml["has_pending_changes"] = True
    assert await changed_file() == "garden-sensor.yaml"
    assert not up_to_date(entry)
    assert "garden-sensor" not in str(await async_get_config_entry_diagnostics(hass, entry))
    yaml.update(has_pending_changes=False, expected_config_hash="22222222")
    esphome.image = make_image(public_key, build=5)
    assert await changed_file() == "garden-sensor.yaml"
    broker.say("1.3.0 (build 5)", "1.3.0 (build 5)")
    assert await changed_file() is None

    # The next build is on the device before ESPHome's state says anything new
    esphome.image = make_image(public_key, build=6)
    broker.say("1.3.0 (build 6)", "1.3.0 (build 6)")
    assert await changed_file() is None
    yaml["has_pending_changes"] = True
    assert await changed_file() == "garden-sensor.yaml"

    # A build from another computer
    yaml["has_pending_changes"] = False
    broker.say("1.3.0 (build 9)", "1.3.0 (build 9)")
    assert await changed_file() is None
    assert not up_to_date(entry)
    downloads = esphome.downloads
    assert await changed_file() is None
    assert esphome.downloads == downloads


async def test_up_to_date_only_while_esphome_answers(
    hass, entry, esphome, broker, public_key, changed_file
):
    esphome.image = make_image(public_key, build=4)  # as on the device
    hass.data[WATCHERS] = {"somebody"}
    await changed_file()
    assert up_to_date(entry)
    await esphome.server.close()
    await changed_file()
    assert not up_to_date(entry)


async def test_a_device_that_esphome_does_not_have(
    hass, entry, esphome, broker, public_key, changed_file
):
    def is_missing():
        return entry.runtime_data.snapshot()["devices"][0]["not_in_esphome"]

    yaml = esphome.devices["garden-sensor.yaml"]["device"]
    esphome.image = make_image(public_key, product="porch")
    assert not is_missing()  # nobody has asked ESPHome
    hass.data[WATCHERS] = {"somebody"}
    await changed_file()
    assert is_missing()

    # Its build is gone, so it can be of any product
    esphome.files = []
    yaml["expected_config_hash"] = "22222222"
    await changed_file()
    assert not is_missing()
    # Never built, but the name says it
    yaml["loaded_integrations"] = []
    await changed_file()
    assert not is_missing()
    yaml["name"] = "porch"
    await changed_file()
    assert is_missing()
    await esphome.server.close()
    await changed_file()
    assert not is_missing()


async def test_changes_with_the_same_product_or_another_key(
    hass, entry, esphome, broker, public_key, changed_file
):
    title = entry.runtime_data.snapshot()["devices"][0]["name"]
    esphome.image = make_image(public_key, build=5)
    esphome.add("a-window", title="Window")
    esphome.add("b-window", title=title)
    del esphome.devices["garden-sensor.yaml"]
    hass.data[WATCHERS] = {"somebody"}
    assert await changed_file() == "b-window.yaml"
    assert esphome_file(entry) == "b-window.yaml"
    esphome.image = make_image("another", build=6)
    for yaml in esphome.devices.values():
        yaml["device"]["expected_config_hash"] = "22222222"
    assert await changed_file() is None
    assert esphome_file(entry) is None


async def test_an_open_page_asks_esphome_at_once(hass, ws, esphome, broker, public_key):
    asked = esphome.asked
    assert (await ws("subscribe"))["success"]
    while esphome.asked == asked:
        await asyncio.sleep(0.01)
    assert len(hass.data[WATCHERS]) == 1
    await ws.client.close()
    await hass.async_block_till_done()
    assert not hass.data[WATCHERS]


async def test_an_older_esphome_shows_no_changes(hass, esphome, broker, changed_file):
    hass.data[WATCHERS] = {"somebody"}
    yaml = esphome.devices["garden-sensor.yaml"]["device"]
    del yaml["has_pending_changes"]
    assert await changed_file() is None
    assert esphome.downloads == 0


async def test_an_edit_that_deletes_the_build(
    hass, entry, esphome, broker, public_key, changed_file
):
    """Home Assistant has just started, so it never saw the build."""
    hass.data[WATCHERS] = {"somebody"}
    yaml = esphome.devices["garden-sensor.yaml"]
    yaml["device"]["has_pending_changes"] = True
    esphome.files = []
    assert await changed_file() == "garden-sensor.yaml"
    assert esphome_file(entry) == "garden-sensor.yaml"
    assert not up_to_date(entry)

    # ESPHome can't read the YAML, and its name says the product
    yaml["config"], config = None, yaml["config"]
    yaml["device"]["expected_config_hash"] = "22222222"
    assert await changed_file() == "garden-sensor.yaml"
    # Another key, or no updates any more
    for updates in ({"public_key": "another"}, None):
        yaml["config"] = {"espnow2mqtt_device": {"updates": updates}}
        yaml["device"]["expected_config_hash"] += "3"
        assert await changed_file() is None
        assert esphome_file(entry) is None
    # A name of its own
    config["espnow2mqtt_device"]["updates"]["product"] = "garden_sensor"
    yaml["config"] = config
    yaml["device"].update(name="porch", expected_config_hash="44444444")
    assert await changed_file() == "garden-sensor.yaml"

    # The next build is there again, and somebody installs it
    esphome.files = ["firmware.ota.bin"]
    esphome.image = make_image(public_key, build=5)
    yaml["device"].update(has_pending_changes=False, expected_config_hash="55555555")
    assert await changed_file() == "garden-sensor.yaml"
    broker.say("1.3.0 (build 5)", "1.3.0 (build 5)")
    assert await changed_file() is None
    assert up_to_date(entry)


async def test_the_page_says_why_it_knows_no_changes(hass, entry, esphome, broker, changed_file):
    def problem():
        return entry.runtime_data.snapshot()["esphome_problem"]

    assert problem() is None
    hass.data[WATCHERS] = {"somebody"}
    esphome.devices["garden-sensor.yaml"]["device"]["has_pending_changes"] = True
    esphome.add("porch", {"public_key": "another"})
    download, downloads = esphome.download, []

    async def drop(request):
        """Answer for the first file only."""
        downloads.append(request)
        if len(downloads) > 1:
            request.transport.close()
        return await download(request)

    esphome.download = drop
    # What it said before it was gone still counts
    assert await changed_file() == "garden-sensor.yaml"
    assert "can't reach ESPHome" in problem()
    esphome.download = download
    assert await changed_file() == "garden-sensor.yaml"
    assert problem() is None
    esphome.password = "secret"
    assert await changed_file() == "garden-sensor.yaml"
    await changed_file()
    assert "asks for a password" in problem()


async def test_a_build_hides_no_changes_of_another_device(
    hass, entry, esphome, broker, public_key, changed_file
):
    hass.data[WATCHERS] = {"somebody"}
    esphome.add("porch", {"public_key": public_key, "product": "porch"})
    esphome.go_on.clear()
    build = asyncio.create_task(
        entry.runtime_data.installs.builder.async_build(
            "porch", "Porch", esphome_builder.Build(), lambda updates: None
        )
    )
    while not esphome.built:
        await asyncio.sleep(0)  # the clock stands still
    esphome.devices["garden-sensor.yaml"]["device"]["has_pending_changes"] = True
    assert await changed_file() == "garden-sensor.yaml"
    esphome.go_on.set()
    await build
    assert await changed_file() == "garden-sensor.yaml"


async def test_a_wrong_password_is_tried_once(hass, esphome, broker, changed_file):
    esphome.password = "secret"
    hass.data[WATCHERS] = {"somebody"}
    assert await changed_file() is None
    esphome.password = None
    asked = esphome.asked
    assert await changed_file() is None
    assert esphome.asked == asked


@pytest.fixture
def set_options(hass, entry):
    async def set_options(**options):
        """Return the errors in the form."""
        form = await hass.config_entries.options.async_init(entry.entry_id)
        shown = {str(key): key.description for key in form["data_schema"].schema}
        assert "suggested_value" not in (shown["password"] or {})
        options = {"report_problems": True, **options}
        result = await hass.config_entries.options.async_configure(form["flow_id"], options)
        await hass.async_block_till_done()
        return result.get("errors")

    return set_options


async def test_an_esphome_somewhere_else(hass, entry, elsewhere, set_options):
    assert not await set_options(url=f"{elsewhere.url}/device/garden-sensor")
    assert entry.options == {"report_problems": True, "url": elsewhere.url}
    assert entry.runtime_data.snapshot()["has_esphome"]
    assert entry.runtime_data.snapshot()["esphome_page"] == elsewhere.url
    assert elsewhere.url not in str(await async_get_config_entry_diagnostics(hass, entry))
    assert await entry.runtime_data.installs.builder.async_build(
        "garden_sensor", "Garden", esphome_builder.Build(), lambda updates: None
    )
    # Changing something else doesn't need ESPHome
    await elsewhere.server.close()
    assert not await set_options(url=elsewhere.url, report_problems=False)
    assert entry.options["report_problems"] is False
    assert not await set_options()
    assert not entry.runtime_data.snapshot()["has_esphome"]


async def test_an_esphome_with_a_password(hass, entry, elsewhere, set_options, aiohttp_server):
    elsewhere.password = "secret"
    url = elsewhere.url
    assert await set_options(url=url) == {"password": "esphome_needs_login"}
    wrong = {"url": url, "username": "me", "password": "wrong"}
    assert await set_options(**wrong) == {"password": "esphome_login_refused"}
    assert not await set_options(url=url, username="me", password="secret")
    logins = elsewhere.logins
    for _ in range(2):
        assert await entry.runtime_data.installs.builder.async_build(
            "garden_sensor", "Garden", esphome_builder.Build(), lambda updates: None
        )
    assert elsewhere.logins == logins + 1  # the token stays valid
    assert "secret" not in str(await async_get_config_entry_diagnostics(hass, entry))

    # An empty password keeps the old one, but only for the same address and name
    assert not await set_options(url=url, username="me", report_problems=False)
    assert entry.options["password"] == "secret"
    assert await set_options(url=url, username="you") == {"password": "esphome_login_refused"}
    other = await aiohttp_server(elsewhere.app())
    other_url = f"http://{other.host}:{other.port}"
    assert await set_options(url=other_url, username="me") == {"password": "esphome_login_refused"}


async def test_an_address_without_esphome(set_options, aiohttp_server, socket_enabled):
    server = await aiohttp_server(web.Application())
    url = f"http://{server.host}:{server.port}"
    assert await set_options(url=url) == {"url": "esphome_too_old"}
    await server.close()
    assert await set_options(url=url) == {"url": "esphome_away"}
    assert await set_options(url="ftp://192.0.2.1") == {"url": "invalid_address"}


@pytest.mark.parametrize(
    ("typed", "url"),
    [
        ("192.0.2.10", "http://192.0.2.10:6052"),
        (" 192.0.2.10:80/ ", "http://192.0.2.10"),
        ("nas.local:6052/device/garden?tab=logs#x", "http://nas.local:6052"),
        ("https://esphome.example.com", "https://esphome.example.com"),
        ("https://example.com/esphome/", "https://example.com/esphome"),
    ],
)
def test_the_address_as_people_type_it(typed, url):
    assert esphome_builder.full_url(typed) == url


@pytest.mark.parametrize("typed", ["http://", "ftp://192.0.2.10", "http://me:pw@192.0.2.10", "a:b"])
def test_what_is_no_address(typed):
    with pytest.raises(ValueError):
        esphome_builder.full_url(typed)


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
