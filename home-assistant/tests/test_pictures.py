"""A picture of a camera, from the pieces that the bridge passes on to Home Assistant's image."""

import os
import subprocess
import zlib

from homeassistant.setup import async_setup_component
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
)

from custom_components.espnow2mqtt.const import DOMAIN

DEVICE = "espnow2mqtt/a20203040506"
ENTITY = "image.types_camera"
JPEG = bytes(range(256)) * 20


@pytest.fixture
def expected_lingering_timers():
    return True  # Home Assistant's MQTT client keeps a periodic timer


@pytest.fixture(autouse=True)
def custom_integrations(enable_custom_integrations):
    pass


def pieces(picture, size=None):
    head = zlib.crc32(picture).to_bytes(4, "little") + (size or len(picture)).to_bytes(4, "little")
    return [
        head + start.to_bytes(4, "little") + picture[start : start + 200]
        for start in range(0, len(picture), 200)
    ]


@pytest.fixture
async def camera(hass, mqtt_mock, hass_client):
    """Sends pieces, and returns the picture that Home Assistant then shows."""
    assert await async_setup_component(hass, "http", {})
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    out = subprocess.run([os.environ["DUMP_MESSAGES"]], check=True, capture_output=True, text=True)
    messages = [line.split("\t") for line in out.stdout.splitlines()]
    messages.append(["types_reachable", "espnow2mqtt/bridge/availability", "online"])
    for wanted in ("bridge", "types", "types_reachable"):
        for name, topic, payload in messages:
            if name == wanted:
                # The image hears whether it is available only once it is there
                async_fire_mqtt_message(hass, topic, payload)
                await hass.async_block_till_done()
    client = await hass_client()

    async def camera(*payloads):
        mqtt_mock.async_publish.reset_mock()
        for payload in payloads:
            async_fire_mqtt_message(hass, f"{DEVICE}/picture/camera", payload)
        await hass.async_block_till_done()
        for published in mqtt_mock.async_publish.call_args_list:
            topic, payload, _, retain = published.args[:4]
            assert topic == f"{DEVICE}/image/camera"
            assert not retain
            async_fire_mqtt_message(hass, topic, payload)
        await hass.async_block_till_done()
        response = await client.get(f"/api/image_proxy/{ENTITY}")
        return await response.read() if response.status == 200 else None

    return camera


async def test_a_picture_comes_in_pieces(hass, camera):
    assert hass.states.get(ENTITY).state == "unknown"
    assert await camera(*pieces(JPEG)[:-1]) is None
    assert await camera(pieces(JPEG)[-1]) == JPEG
    assert hass.states.get(ENTITY).state != "unknown"
    assert await camera(*pieces(b"small")) == b"small"
    twice = [piece for piece in pieces(JPEG) for _ in range(2)]
    assert await camera(*twice) == JPEG


async def test_a_picture_with_a_hole_is_dropped(camera):
    second = JPEG[::-1]
    assert await camera(*pieces(JPEG)) == JPEG
    whole = pieces(second)
    assert await camera(*whole[:5], *whole[6:]) == JPEG
    assert await camera(*whole[1:]) == JPEG
    assert await camera(*whole[:-1], whole[-1][:-1] + b"?") == JPEG
    # The next one can begin before the end of the last one
    assert await camera(*pieces(b"another" * 100)[:2], *whole) == second


async def test_garbage_is_no_picture(camera):
    huge = pieces(JPEG, size=64 * 1024 + 1)
    assert await camera(b"", b"short", bytes(12), bytes(13), b"\xff" * 50, *huge) is None
    assert await camera(*pieces(JPEG)) == JPEG
