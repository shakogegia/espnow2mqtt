"""The radios of a device, such as a transmitter for 433 MHz, as entities on its device of MQTT.

The oldest Home Assistant has no receivers, so those have a test in home-assistant/page.
"""

import asyncio
import json
import os
import subprocess

from homeassistant.components import radio_frequency
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import device_registry as dr, entity_registry as er
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
)
from rf_protocols.commands.ook import OOKCommand

from custom_components.espnow2mqtt import hub as hub_module
from custom_components.espnow2mqtt.const import DOMAIN

MAC = "a20203040506"
BASE = f"espnow2mqtt/{MAC}"
CONFIG = f"homeassistant/device/espnow2mqtt_{MAC}/config"
ONLINE = "espnow2mqtt/bridge/availability"
SENDER = "radio_frequency.types_sender"
UNIQUE_ID = f"espnow2mqtt_{MAC}_sender"
CODE = [350, -10850, 1050, -350]


@pytest.fixture(autouse=True)
def fast(monkeypatch, enable_custom_integrations):
    monkeypatch.setattr(hub_module, "NOTIFY_DELAY", 0)


@pytest.fixture(scope="module")
def messages():
    """What the bridge says about the device with every type, by the topic."""
    out = subprocess.run([os.environ["DUMP_MESSAGES"]], check=True, capture_output=True, text=True)
    lines = [line.split("\t") for line in out.stdout.splitlines()]
    return {topic: payload for name, topic, payload in lines if name in ("bridge", "types")}


async def say(hass, topic, payload):
    text = payload if isinstance(payload, str) else json.dumps(payload)
    async_fire_mqtt_message(hass, topic, text)
    await hass.async_block_till_done()
    await asyncio.sleep(0)  # the hub tells of its bridges a moment later
    await hass.async_block_till_done()


@pytest.fixture
async def entry(hass, mqtt_mock):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    return entry


@pytest.fixture
async def types(hass, entry, messages):
    await say(hass, ONLINE, "online")
    for topic, payload in messages.items():
        await say(hass, topic, payload)


def in_registry(hass):
    entity_id = er.async_get(hass).async_get_entity_id("radio_frequency", DOMAIN, UNIQUE_ID)
    return entity_id and er.async_get(hass).async_get(entity_id)


def on_mqtt(hass):
    """Return the device that MQTT has made."""
    (entry,) = hass.config_entries.async_entries("mqtt")
    return dr.async_get(hass).async_get_device_by_identifier(
        ("mqtt", f"espnow2mqtt_{MAC}"), entry.entry_id
    )


def state(hass):
    found = hass.states.get(SENDER)
    return found and found.state


async def send(hass, repeats=0, timings=CODE, frequency=433_920_000):
    command = OOKCommand(frequency=frequency, timings=timings, repeat_count=repeats)
    await radio_frequency.async_send_command(hass, SENDER, command)


def sent(mqtt_mock):
    calls = [call.args for call in mqtt_mock.async_publish.call_args_list]
    return [payload for topic, payload, *_ in calls if topic == f"{BASE}/set/sender"]


async def test_a_home_without_radios_has_no_integration_for_them(hass, entry):
    assert "radio_frequency" not in hass.config.components
    assert await hass.config_entries.async_unload(entry.entry_id)


async def test_a_transmitter_is_on_the_device_of_mqtt(hass, mqtt_mock, entry, types):
    assert state(hass) == "unknown"
    assert in_registry(hass).device_id == on_mqtt(hass).id
    # No second device with the same name
    assert not dr.async_entries_for_config_entry(dr.async_get(hass), entry.entry_id)

    get = radio_frequency.async_get_transmitters
    assert get(hass, 433_920_000, radio_frequency.ModulationType.OOK) == [SENDER]
    assert get(hass, 868_300_000, radio_frequency.ModulationType.OOK) == []

    (shown,) = entry.runtime_data.snapshot()["devices"]
    listed = {one["key"]: one["entity_id"] for one in shown["entities"]}
    assert listed["sender"] == SENDER


async def test_a_transmitter_sends(hass, mqtt_mock, types):
    await send(hass, repeats=9)
    await send(hass, repeats=1000, timings=[100, 0, -200])
    assert sent(mqtt_mock) == [
        "OOK,433920000,10,350,-10850,1050,-350",
        "OOK,433920000,255,100,-200",
    ]
    assert state(hass) not in ("unknown", "unavailable")


async def test_a_signal_that_is_too_long(hass, mqtt_mock, types):
    await send(hass, timings=[1000, -1000] * 493)  # 2 bytes each
    with pytest.raises(HomeAssistantError) as raised:
        await send(hass, timings=[1000, -1000] * 494)
    assert raised.value.translation_key == "radio_too_long"
    assert len(sent(mqtt_mock)) == 1


async def test_it_is_unavailable_like_the_other_entities(hass, mqtt_mock, types):
    for topic in (ONLINE, f"{BASE}/reachable"):
        await say(hass, topic, "offline")
        assert state(hass) == "unavailable"
        await say(hass, topic, "online")
        assert state(hass) == "unknown"


async def test_the_radios_can_come_before_the_device(hass, mqtt_mock, entry, messages):
    await say(hass, ONLINE, "online")
    await say(hass, f"{BASE}/radio", messages[f"{BASE}/radio"])
    assert state(hass) is None
    await say(hass, CONFIG, messages[CONFIG])
    assert state(hass) == "unknown"


async def test_new_firmware_changes_a_radio(hass, mqtt_mock, types, messages):
    er.async_get(hass).async_update_entity(SENDER, icon="mdi:remote")
    radios = json.loads(messages[f"{BASE}/radio"])
    del radios["sender"]["min_frequency"], radios["sender"]["max_frequency"]
    await say(hass, f"{BASE}/radio", radios)
    # Without a range, it takes every frequency
    await send(hass, frequency=868_300_000)
    assert sent(mqtt_mock) == ["OOK,868300000,1,350,-10850,1050,-350"]
    assert in_registry(hass).icon == "mdi:remote"

    del radios["sender"]
    await say(hass, f"{BASE}/radio", radios)
    assert state(hass) is None
    assert in_registry(hass) is None


async def test_a_forgotten_device_goes_with_its_radios(hass, mqtt_mock, types, messages):
    er.async_get(hass).async_update_entity(SENDER, icon="mdi:remote")
    await say(hass, CONFIG, "")
    assert state(hass) is None
    assert in_registry(hass) is None
    assert on_mqtt(hass) is None
    await say(hass, f"{BASE}/radio", "")

    # It pairs again
    await say(hass, CONFIG, messages[CONFIG])
    await say(hass, f"{BASE}/radio", messages[f"{BASE}/radio"])
    assert state(hass) == "unknown"
    assert in_registry(hass).device_id == on_mqtt(hass).id
    assert in_registry(hass).icon == "mdi:remote"


async def test_the_device_itself_is_left_to_mqtt(hass, mqtt_mock, types):
    """MQTT keeps a device that something else is on, so nothing here removes it."""
    other = MockConfigEntry(domain="other")
    other.add_to_hass(hass)
    er.async_get(hass).async_get_or_create(
        "sensor", "other", "1", config_entry=other, device_id=on_mqtt(hass).id
    )
    await say(hass, CONFIG, "")
    assert in_registry(hass) is None
    assert on_mqtt(hass) is not None


async def test_they_come_back_with_their_device(hass, mqtt_mock, types, messages):
    dr.async_get(hass).async_remove_device(on_mqtt(hass).id)
    await hass.async_block_till_done()
    assert state(hass) in (None, "unavailable")
    await say(hass, CONFIG, "")  # MQTT does it itself with a real broker
    await say(hass, CONFIG, messages[CONFIG])
    assert state(hass) == "unknown"
    assert in_registry(hass).device_id == on_mqtt(hass).id


async def test_a_restart_finds_that_a_radio_is_gone(hass, mqtt_mock, entry, types):
    assert await hass.config_entries.async_unload(entry.entry_id)
    await hass.async_block_till_done()
    assert state(hass) == "unavailable"
    assert await hass.config_entries.async_setup(entry.entry_id)
    await say(hass, f"{BASE}/radio", {})
    assert in_registry(hass) is None


async def test_a_reload_keeps_them(hass, mqtt_mock, entry, types, messages):
    assert await hass.config_entries.async_reload(entry.entry_id)
    await say(hass, ONLINE, "online")
    await say(hass, CONFIG, messages[CONFIG])
    await say(hass, f"{BASE}/radio", messages[f"{BASE}/radio"])
    assert state(hass) == "unknown"
    await send(hass)
    assert len(sent(mqtt_mock)) == 1


async def test_a_disabled_one_stays_away(hass, mqtt_mock, types, messages):
    radios = json.loads(messages[f"{BASE}/radio"])
    er.async_get(hass).async_update_entity(SENDER, disabled_by=er.RegistryEntryDisabler.USER)
    await hass.async_block_till_done()
    assert state(hass) is None
    for name in ("Other", "Sender"):
        radios["sender"]["name"] = name
        await say(hass, f"{BASE}/radio", radios)
    assert state(hass) is None
    assert in_registry(hass).disabled_by


async def test_what_it_does_not_understand_is_left_out(hass, mqtt_mock, types, messages):
    radios = json.loads(messages[f"{BASE}/radio"])
    odd = {
        "a": 1,
        "b": {"platform": "sensor", "unique_id": "x"},
        "c": {"platform": "radio_frequency"},
        "d": radios["sender"] | {"schema": "relay", "unique_id": f"{UNIQUE_ID}_2"},
    }
    await say(hass, f"{BASE}/radio", odd | radios)
    assert state(hass) == "unknown"
    assert hass.states.async_entity_ids("radio_frequency") == [SENDER]
    await say(hass, f"{BASE}/radio", "[")
    assert state(hass) is None
