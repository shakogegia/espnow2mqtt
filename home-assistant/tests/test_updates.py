"""Firmware that somebody drops on the page of a device."""

import asyncio
import json
import struct
import threading

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import encode_dss_signature
import pytest
from pytest_homeassistant_custom_component.common import async_fire_mqtt_message

from custom_components.espnow2mqtt import firmware, installs, updates as updates_module

# pytest finds the fixtures of the other file by their names here
from test_integration import (  # noqa: F401
    BASE,
    BRIDGE,
    MAC,
    device,
    entry,
    fast,
    messages,
    ready,
    send,
    ws,
)

URL = f"/api/espnow2mqtt/firmware/{MAC}"
OTHER_KEY = firmware.make_key().decode()


def make_image(public_key, product="garden_sensor", build=5, chip=5, size=4321):
    facts = firmware.UPDATES.pack(
        firmware.LABEL, product.encode(), b"1.3.0", public_key.encode(), build
    )
    head = bytes([0xE9]) + bytes(11) + bytes([chip]) + bytes(19) + firmware.APP_MAGIC
    return (head + bytes(300) + facts).ljust(size, b"\x5a")


def make_esp8266_image(public_key, **more):
    """The app is behind the bootloader, and knows the length and the CRC of the file."""
    app = make_image(public_key, **more).replace(firmware.APP_MAGIC, bytes(4))
    image = bytearray(bytes([0xE9]).ljust(4096, b"\xaa") + app)
    struct.pack_into("<II", image, 4112, len(image), 0)
    struct.pack_into("<I", image, 4116, firmware.esp8266_crc(bytes(image)))
    return bytes(image)


class Broker:
    """Keeps messages as an MQTT server does, and has a bridge that reads the manifest."""

    def __init__(self, hass):
        self.hass = hass
        self.kept = {}
        self.installs = []
        self.loses = ""  # the end of a topic
        self.bridge_reads = True

    async def publish(self, topic, payload, *_, **__):
        if topic.endswith("/end"):
            for kept, content in self.kept.items():
                async_fire_mqtt_message(self.hass, kept, content, retain=True)
            async_fire_mqtt_message(self.hass, topic, payload)
        elif topic.startswith(firmware.TOPIC):
            self.kept.pop(topic, None)
            if payload and not (self.loses and topic.endswith(self.loses)):
                self.kept[topic] = payload
            if topic.count("/") == 2 and payload and self.bridge_reads:
                build, _ = firmware.read_manifest(payload)
                self.say(latest=f"1.3.0 (build {build})")
        elif topic.endswith("/set/e2m_update"):
            self.installs.append(payload)

    def say(self, installed="1.2.0 (build 4)", latest="1.2.0 (build 4)", **more):
        status = {"title": "garden_sensor", "installed_version": installed,
                  "latest_version": latest, "in_progress": False, **more}  # fmt: skip
        async_fire_mqtt_message(self.hass, f"{BASE}/update", json.dumps(status))


@pytest.fixture
async def broker(hass, ws, mqtt_mock, monkeypatch):
    monkeypatch.setattr(updates_module, "READ_TIMEOUT", 3)
    monkeypatch.setattr(installs, "OFFER_TIMEOUT", 0.1)
    monkeypatch.setattr(installs, "START_TIMEOUT", 0.1)
    broker = Broker(hass)
    mqtt_mock.async_publish.side_effect = broker.publish
    broker.say()
    await hass.async_block_till_done()
    return broker


@pytest.fixture
async def public_key(ws, entry):
    assert (await ws("create_firmware_key"))["success"]
    return entry.runtime_data.snapshot()["firmware_key"]


@pytest.fixture
async def upload(hass, hass_client, broker):
    client = await hass_client()

    async def upload(image):
        response = await client.post(URL, data=image)
        return response.status, (await response.json()).get("code")

    return upload


# The key


async def test_the_key_is_made_once_and_stays(hass, ws, entry):
    assert entry.runtime_data.snapshot()["firmware_key"] is None
    assert (await ws("firmware_key"))["result"] == {"key": None}
    assert (await ws("create_firmware_key"))["success"]
    public = entry.runtime_data.snapshot()["firmware_key"]
    private = (await ws("firmware_key"))["result"]["key"]
    assert firmware.public_text(firmware.load_key(private.encode())) == public

    assert (await ws("create_firmware_key"))["success"]
    await hass.config_entries.async_reload(entry.entry_id)
    assert entry.runtime_data.snapshot()["firmware_key"] == public


async def test_a_key_of_the_command_line_can_move_in(ws, entry):
    assert (await ws("set_firmware_key", key=f"\n{OTHER_KEY}  "))["success"]
    public = firmware.public_text(firmware.load_key(OTHER_KEY.encode()))
    assert entry.runtime_data.snapshot()["firmware_key"] == public
    for wrong in ("", "hello", public, OTHER_KEY[:80]):
        error = (await ws("set_firmware_key", key=wrong))["error"]
        assert error["translation_key"] == "invalid_firmware_key"
    assert entry.runtime_data.snapshot()["firmware_key"] == public


async def test_the_event_loop_stays_free(hass, ws, entry, broker, upload, monkeypatch):
    """Home Assistant does nothing else while its event loop makes a key or signs a firmware."""
    ran_in = {}

    def watch(name):
        work = getattr(firmware, name)

        def watched(*args):
            ran_in[name] = threading.get_ident()
            return work(*args)

        monkeypatch.setattr(firmware, name, watched)

    for name in ("make_key", "find_updates", "make_manifest", "make_blocks", "check_published"):
        watch(name)
    assert (await ws("create_firmware_key"))["success"]
    image = make_image(entry.runtime_data.snapshot()["firmware_key"])
    assert await upload(image) == (200, None)
    assert len(ran_in) == 5
    assert threading.get_ident() not in ran_in.values()


# The firmware


async def test_a_firmware_is_signed_and_installed(upload, broker, public_key):
    old = {f"{firmware.TOPIC}/garden_sensor/4/{i}": b"old" for i in range(3)}
    broker.kept = {**old, f"{firmware.TOPIC}/garden_two": b"another product"}
    # More pieces than go out at once
    image = make_image(public_key, size=firmware.BLOCK * 60 + 1)
    assert await upload(image) == (200, None)
    assert broker.installs == ["INSTALL"]

    base = f"{firmware.TOPIC}/garden_sensor"
    manifest = broker.kept.pop(base)
    assert broker.kept.pop(f"{firmware.TOPIC}/garden_two")
    assert b"".join(broker.kept[f"{base}/5/{i}"] for i in range(61)) == image
    assert len(broker.kept) == 61

    signed, signature = manifest[:-64], manifest[-64:]
    point = firmware.base64.b64decode(public_key)
    key = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), point)
    der = encode_dss_signature(*(int.from_bytes(signature[i : i + 32], "big") for i in (0, 32)))
    key.verify(der, signed, ec.ECDSA(hashes.SHA256()))


@pytest.mark.parametrize(
    ("change", "error"),
    [
        ({"product": "other"}, "other_product"),
        ({"build": 4}, "old_build"),
        ({"chip": 0}, "other_chip"),
        ({"public_key": firmware.public_text(firmware.load_key(OTHER_KEY.encode()))},
         "other_firmware_key"),
    ],
)  # fmt: skip
async def test_what_does_not_fit_goes_nowhere(upload, broker, public_key, change, error):
    assert await upload(make_image(**{"public_key": public_key, **change})) == (400, error)
    assert broker.kept == {}
    assert broker.installs == []


async def test_files_that_are_no_firmware(upload, broker, public_key):
    image = make_image(public_key)
    assert await upload(b"") == (400, "no_firmware")
    assert await upload(b"esphome:\n  name: test" * 9) == (400, "no_firmware")
    assert await upload(bytes([0xE9]) + bytes(4000) + image) == (400, "factory_firmware")
    assert await upload(image[:300]) == (400, "firmware_without_updates")
    assert broker.kept == {}


async def test_a_firmware_for_an_esp8266(entry, upload, broker, public_key):
    image = make_esp8266_image(public_key)
    assert await upload(image[:-1] + b"x") == (400, "damaged_firmware")
    device = entry.runtime_data._devices[MAC]
    device.model = "ESP32-C3"
    assert await upload(image) == (400, "other_chip")
    device.model = "ESP8266"
    assert await upload(make_image(public_key)) == (400, "other_chip")
    assert broker.kept == {}
    assert await upload(image) == (200, None)
    assert broker.installs == ["INSTALL"]


async def test_the_warning_for_an_esp8266_is_no_problem(hass, entry, broker, messages, send):
    def update():
        return entry.runtime_data.snapshot()["devices"][0]["update"]

    broker.say(latest="1.3.0 (build 5)", release_summary="No room")
    await hass.async_block_till_done()
    assert update()["problem"] == "No room"
    warning = "<ha-alert alert-type='warning'>An ESP8266 can't go back.</ha-alert>"
    broker.say(latest="1.3.0 (build 5)", release_summary=warning)
    await hass.async_block_till_done()
    assert update()["problem"] == ""
    broker.say(latest="1.3.0 (build 5)", release_summary=f"{warning}No room")
    await hass.async_block_till_done()
    assert update()["problem"] == "No room"


async def test_without_a_key(upload, broker):
    public = firmware.public_text(firmware.load_key(OTHER_KEY.encode()))
    assert await upload(make_image(public)) == (400, "no_firmware_key")


async def test_the_state_of_the_device_and_the_bridge(hass, upload, broker, public_key, send):
    image = make_image(public_key)
    broker.say(title="")
    assert await upload(image) == (400, "update_bridge_first")
    broker.say(in_progress=True)
    assert await upload(image) == (400, "update_running")
    await send(topic=f"{BASE}/update")
    assert await upload(image) == (400, "updates_off")
    broker.say()
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    assert await upload(image) == (400, "bridge_offline")
    assert broker.kept == {}


async def test_a_newer_build_on_the_server_stays(upload, broker, public_key):
    broker.bridge_reads = False
    assert await upload(make_image(public_key, build=6)) == (400, "firmware_not_offered")
    before = dict(broker.kept)
    assert await upload(make_image(public_key, build=5)) == (400, "newer_build_published")
    assert broker.kept == before
    assert broker.installs == []
    # The same file again is another try
    broker.bridge_reads = True
    assert await upload(make_image(public_key, build=6)) == (200, None)
    assert broker.installs == ["INSTALL"]


async def test_an_upload_is_done_when_the_installation_starts(
    hass, upload, broker, public_key, monkeypatch
):
    monkeypatch.setattr(installs, "START_TIMEOUT", 5)
    # The last try failed, which says nothing about this one
    broker.say(latest="1.3.0 (build 5)", release_summary="No room")
    await hass.async_block_till_done()
    running = asyncio.create_task(upload(make_image(public_key)))
    async with asyncio.timeout(5):
        while not broker.installs:
            await asyncio.sleep(0.01)
    await asyncio.sleep(0.1)
    assert not running.done()
    broker.say(latest="1.3.0 (build 5)", in_progress=True)
    async with asyncio.timeout(2):
        assert await running == (200, None)


async def test_a_server_that_forgets_is_noticed(upload, broker, public_key):
    assert await upload(make_image(public_key, size=9000)) == (200, None)
    before = dict(broker.kept)
    broker.installs.clear()
    broker.loses = "/6/1"
    assert await upload(make_image(public_key, build=6, size=9000)) == (400, "firmware_not_kept")
    assert broker.installs == []
    # Devices still get the older one, whole
    assert broker.kept == before


async def test_the_activity_says_how_long_the_download_took(hass, entry, broker, freezer):
    async def run(*steps):
        for seconds, percent in steps:
            freezer.tick(seconds)
            broker.say(latest="1.3.0 (build 5)", in_progress=True, update_percentage=percent)
            await hass.async_block_till_done()
        freezer.tick(20)  # the restart
        broker.say("1.3.0 (build 5)", "1.3.0 (build 5)")
        await hass.async_block_till_done()
        broker.say()
        await hass.async_block_till_done()
        entries = entry.runtime_data.snapshot()["activity"]
        return [e["seconds"] for e in entries if e["type"] == "updated"][-2]

    # A sleeping device starts late, and this one loses the connection once
    assert await run((0, None), (900, 0), (60, 50), (30, 0), (59, 50), (59, 100)) == 118
    # Home Assistant came back in the middle of it
    assert await run((0, None), (0, 40), (60, 100)) is None


async def test_the_activity_says_where_the_time_of_a_download_went(hass, entry, broker):
    for percent in (None, 0, 100):
        broker.say(latest="1.3.0 (build 5)", in_progress=True, update_percentage=percent)
        await hass.async_block_till_done()
        async_fire_mqtt_message(
            hass,
            f"espnow2mqtt/{MAC}/download",
            '{"storing_ms":26300,"waiting_ms":400,"lost":14,"size":430000,"long_fast":0,'
            '"long":0,"fast":400,"normal":30,"mbit_11":1900,"mbit_5":0,"mbit_1":150,'
            '"unconfirmed":2,"packet_us":1900}',
        )
        await hass.async_block_till_done()
    broker.say("1.3.0 (build 5)", "1.3.0 (build 5)")
    await hass.async_block_till_done()
    activity = entry.runtime_data.snapshot()["activity"]
    updated = next(e for e in activity if e["type"] == "updated")
    assert (updated["storing"], updated["waiting"], updated["lost"]) == (26, 0, 14)
    assert (updated["size"], updated["fast"], updated["mbit_11"]) == (430000, 400, 1900)


async def test_only_administrators_upload(hass, hass_client, hass_read_only_access_token, broker):
    client = await hass_client(hass_read_only_access_token)
    assert (await client.post(URL, data=b"x")).status == 401
