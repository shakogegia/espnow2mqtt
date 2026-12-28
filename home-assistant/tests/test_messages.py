"""Gives the bridge's messages to Home Assistant's own MQTT entities."""

import logging
import os
import subprocess

from homeassistant.helpers import (
    area_registry as ar,
    device_registry as dr,
    entity_registry as er,
)
from homeassistant.setup import async_setup_component
import pytest
from pytest_homeassistant_custom_component.common import async_fire_mqtt_message, async_mock_service

BEFORE = {
    "sensor.test_temp": "21.5",
    "binary_sensor.test_door": "on",
    "sensor.test_status": 'say "hi"',
    "number.test_level": "5",
    "switch.test_relay": "on",
    "select.test_mode": "eco",
}


@pytest.fixture(scope="session")
def messages():
    out = subprocess.run(
        [os.environ["DUMP_MESSAGES"]], check=True, capture_output=True, text=True
    ).stdout
    found = {}
    for line in out.splitlines():
        name, topic, payload = line.split("\t")
        found.setdefault(name, []).append((topic, payload))
    return found


@pytest.fixture
async def send(hass, mqtt_mock, messages, caplog):
    async def send(name):
        for topic, payload in messages[name]:
            async_fire_mqtt_message(hass, topic, payload)
            await hass.async_block_till_done()
        problems = [
            text
            # asyncio complains about a slow computer, with the path of this folder
            for text in (
                r.getMessage()
                for r in caplog.records
                if r.levelno >= logging.WARNING and r.name != "asyncio"
            )
            if any(ours in text for ours in ("espnow2mqtt", "Template", "sensor.test", "Invalid"))
        ]
        assert not problems

    await send("bridge")
    await send("device")
    # The broker retains it. These tests have no broker, so it comes last.
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    await hass.async_block_till_done()
    return send


def states(hass, entity_ids):
    return {entity_id: hass.states.get(entity_id).state for entity_id in entity_ids}


async def test_every_entity_appears_on_a_device_behind_the_bridge(hass, send):
    assert hass.states.get("button.test_restart")
    assert hass.states.get("button.test_forget_device")
    devices = {next(iter(d.identifiers))[1]: d for d in dr.async_get(hass).devices}
    device = devices["espnow2mqtt_a10203040506"]
    bridge = devices["espnow2mqtt_bridge_b10203040506"]
    assert device.via_device_id == bridge.id


async def test_the_bridge_joins_the_device_of_its_esphome_entry(hass, send):
    bridge = next(
        d
        for d in dr.async_get(hass).devices
        if next(iter(d.identifiers))[1] == "espnow2mqtt_bridge_b10203040506"
    )
    # ESPHome registers its devices with this connection
    assert bridge.connections == {(dr.CONNECTION_NETWORK_MAC, "b1:02:03:04:05:06")}


async def test_a_report_sets_the_states_and_fires_the_event(hass, send):
    await send("full")
    assert states(hass, BEFORE) == BEFORE
    assert hass.states.get("event.test_button").attributes["event_type"] == "hold"


async def test_a_button_starts_an_automation_once_for_each_press(hass, send):
    # As in docs/actions.md
    presses = async_mock_service(hass, "light", "toggle")
    trigger = {
        "trigger": "event.received",
        "target": {"entity_id": "event.test_button"},
        "options": {"event_type": ["hold"]},
    }
    action = {"action": "light.toggle", "target": {"entity_id": "light.desk"}}
    assert await async_setup_component(
        hass, "automation", {"automation": {"triggers": [trigger], "actions": [action]}}
    )
    await hass.async_block_till_done()

    await send("full")
    assert len(presses) == 1
    for state in ("offline", "online"):
        async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", state)
        await hass.async_block_till_done()
    assert hass.states.get("event.test_button").state not in ("unknown", "unavailable")
    assert len(presses) == 1
    await send("full")
    assert len(presses) == 2


async def test_a_device_that_is_gone_is_unavailable(hass, send):
    changed = []
    hass.bus.async_listen(
        "state_changed",
        lambda event: changed.append(event.data["entity_id"]),
    )
    await send("awake")
    await send("full")
    await send("diagnostics")
    press = hass.states.get("event.test_button").state
    ours = [s.entity_id for s in hass.states.async_all() if ".test_" in s.entity_id]
    changed.clear()
    await send("gone")
    # Its last press stays, and so does what tells the user where it was and since when
    stays = {
        "button.test_forget_device",
        "event.test_button",
        "event.test_start",
        "sensor.test_connected_through",
        "sensor.test_last_seen",
        "sensor.test_packet_loss",
        "sensor.test_signal_strength",
    }
    gone = {e for e in ours if hass.states.get(e).state == "unavailable"}
    assert gone == set(ours) - stays
    assert set(BEFORE) < gone
    assert "button.test_restart" in gone

    await send("awake")
    assert states(hass, BEFORE) == BEFORE
    assert hass.states.get("event.test_button").state == press
    assert "event.test_button" not in changed  # so no automation runs


async def test_the_devices_of_a_bridge_that_is_off_are_unavailable(hass, send):
    await send("full")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "offline")
    await hass.async_block_till_done()
    ours = [s for s in hass.states.async_all() if ".test_" in s.entity_id]
    assert ours
    assert {s.state for s in ours} == {"unavailable"}


async def test_a_partial_report_leaves_the_other_entities_alone(hass, send):
    await send("full")
    await send("partial")
    assert states(hass, BEFORE) == {**BEFORE, "sensor.test_temp": "22.5"}


async def test_an_unknown_value_shows_as_unknown(hass, send):
    await send("full")
    await send("unknown")
    assert states(hass, BEFORE) == dict.fromkeys(BEFORE, "unknown")


async def test_a_changed_description_removes_and_moves_entities(hass, send, messages):
    await send("full")
    # Both messages come at once. Home Assistant is still busy with a new date when it gets the
    # second one, and would then skip the entities after it
    for topic, payload in messages["changed"]:
        async_fire_mqtt_message(hass, topic, payload)
    await hass.async_block_till_done()
    assert hass.states.get("sensor.test_temp") is None
    assert hass.states.get("binary_sensor.test_door") is None
    assert hass.states.get("date.test_since") is not None
    assert hass.states.get("sensor.test_door") is not None
    assert hass.states.get("switch.test_relay").state == "on"


async def test_removing_the_retained_values_changes_no_state(hass, send, messages):
    assert [topic.rsplit("/")[-1] for topic, _ in messages["removals"]] == [
        "level",
        "relay",
        "mode",
    ]
    await send("full")
    await send("removals")
    assert states(hass, BEFORE) == BEFORE


async def test_a_firmware_shows_as_an_update(hass, send, messages, mqtt_mock):
    def update():
        return hass.states.get("update.test_firmware")

    assert update() is None
    await send("updating")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    await send("update_none")
    assert update().state == "off"
    assert update().attributes["title"] == "garden_sensor"
    for topic, payload in messages["update_ready"]:
        async_fire_mqtt_message(hass, topic, payload)
        await hass.async_block_till_done()
        assert update().state == "on", payload

    await hass.services.async_call(
        "update", "install", {"entity_id": "update.test_firmware"}, blocking=True
    )
    topic, payload, *_ = mqtt_mock.async_publish.call_args.args
    assert (topic, payload) == ("espnow2mqtt/a10203040506/set/e2m_update", "INSTALL")

    await send("update_runs")
    assert update().attributes["in_progress"] is True
    assert update().attributes["update_percentage"] == 40
    await send("update_failed")
    assert update().attributes["in_progress"] is False
    assert update().attributes["release_summary"] == "No room"
    await send("update_risky")
    summary = update().attributes["release_summary"]
    assert "can't go back to its old firmware" in summary
    assert summary.endswith("</ha-alert>No room")

    # The next firmware takes no updates
    await send("changed")


async def test_a_firmware_shows_when_it_was_built(hass, send, freezer):
    """ESPHome numbers a build by its time, which nobody can read."""
    freezer.move_to("2026-12-28T20:00:00Z")
    await hass.config.async_update(time_zone="Asia/Tokyo")

    async def versions(name):
        await send(name)
        shown = hass.states.get("update.test_firmware")
        return shown.state, *(shown.attributes[f"{of}_version"] for of in ("installed", "latest"))

    await send("updating")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    dated = ("on", "29 Dec 2026, 04:24", "1.3.0 (29 Dec 2026, 04:27)")
    assert await versions("update_dated") == dated
    # Two builds of one minute stay two versions
    seconds = ("on", "29 Dec 2026, 04:27:41", "29 Dec 2026, 04:27:59")
    assert await versions("update_same_minute") == seconds
    same = ("off", "29 Dec 2026, 04:27", "29 Dec 2026, 04:27")
    assert await versions("update_same") == same
    # Numbers that somebody chose
    assert await versions("update_numbered") == ("on", "build 5", "build 4000000001")


async def test_an_update_says_that_it_waits(hass, send):
    def summary():
        return hass.states.get("update.test_firmware").attributes["release_summary"]

    await send("updating")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    await send("update_waits")
    assert "starts when it wakes up" in summary()
    await send("update_runs")
    assert summary() == ""


async def test_diagnostics_and_bridge_state(hass, send):
    await send("diagnostics")
    await send("bridge_state")
    found = states(
        hass,
        [
            "sensor.test_signal_strength",
            "sensor.test_packet_loss",
            "sensor.test_connected_through",
            "switch.esp_now_bridge_pair_new_devices",
            "sensor.esp_now_bridge_last_pairing_result",
            "sensor.esp_now_bridge_backup",
            "binary_sensor.esp_now_bridge_connection",
        ],
    )
    assert list(found.values()) == ["-61", "3", 'Hall "plug"', "on", 'Hall "node"', "Off", "on"]
    assert hass.states.get("sensor.test_last_seen").state not in ("unknown", "unavailable")

    # After a restart, the bridge has to hear more first
    await send("diagnostics_early")
    assert hass.states.get("sensor.test_packet_loss").state == "unknown"
    assert hass.states.get("sensor.test_signal_strength").state == "-61"


async def test_a_start_of_a_device_is_an_event_with_its_reason(hass, send):
    # The usual diagnostics messages are no event, and no warning in the log
    await send("diagnostics")
    assert hass.states.get("event.test_start").state == "unknown"

    await send("diagnostics_start")
    start = hass.states.get("event.test_start")
    assert start.attributes["event_type"] == "crash"
    assert start.state not in ("unknown", "unavailable")
    assert hass.states.get("sensor.test_signal_strength").state == "-61"

    await send("diagnostics")
    assert hass.states.get("event.test_start").state == start.state


async def test_the_led_of_the_bridge_is_a_switch_and_goes_with_its_pin(hass, send, mqtt_mock):
    led = "switch.esp_now_bridge_led"
    assert hass.states.get(led) is None
    await send("bridge_led")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    await send("bridge_led_on")
    assert hass.states.get(led).state == "on"
    assert er.async_get(hass).async_get(led).entity_category == "config"
    await hass.services.async_call("switch", "turn_off", {"entity_id": led}, blocking=True)
    topic, payload, *_ = mqtt_mock.async_publish.call_args.args
    assert (topic, payload) == ("espnow2mqtt/bridge/set/led", "OFF")

    await send("bridge")
    assert hass.states.get(led) is None
    assert er.async_get(hass).async_get(led) is None
    assert hass.states.get("switch.esp_now_bridge_pair_new_devices")


async def test_the_chip_temperature_is_disabled_at_first(hass, send):
    sensor = "sensor.esp_now_bridge_chip_temperature"
    await send("bridge_temperature")
    entry = er.async_get(hass).async_get(sensor)
    assert entry.disabled_by is er.RegistryEntryDisabler.INTEGRATION
    assert entry.entity_category == "diagnostic"
    assert hass.states.get(sensor) is None
    await send("bridge")
    assert er.async_get(hass).async_get(sensor) is None


async def test_the_chip_temperature_that_somebody_enabled(hass, send):
    unique_id = "espnow2mqtt_bridge_b10203040506_temperature"
    sensor = er.async_get(hass).async_get_or_create("sensor", "mqtt", unique_id).entity_id
    await send("bridge_temperature")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    await send("bridge_health")
    assert hass.states.get(sensor).state == "42"
    assert hass.states.get(sensor).attributes["unit_of_measurement"] == "°C"
    # The bridge can't read it, or the message is from before an update
    await send("bridge_health_cold")
    assert hass.states.get(sensor).state == "unknown"


async def test_a_new_device_goes_to_the_area_that_it_names(hass, send):
    await send("placed")
    devices, areas = dr.async_get(hass), ar.async_get(hass)
    (device,) = (device for device in devices.devices if device.name == "Meter")
    # Home Assistant makes the area if it isn't there, and names the entity after it
    assert [area.name for area in areas.async_list_areas()] == ["Kitchen"]
    assert areas.async_get_area(device.area_id).name == "Kitchen"
    assert hass.states.get("sensor.kitchen_meter_power")

    # The person has the last word: what the device says later changes nothing
    hall = areas.async_create("Hall")
    devices.async_update_device(device.id, area_id=hall.id)
    await send("placed")
    assert devices.async_get(device.id).area_id == hall.id
    # And a device without an area gets none
    await send("hints")
    (other,) = (device for device in devices.devices if device.name == "Hints")
    assert other.area_id is None


async def test_settings_of_an_entity(hass, send, mqtt_mock):
    await send("hints")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    await hass.async_block_till_done()
    assert hass.states.get("text.hints_secret").attributes["mode"] == "password"
    assert hass.states.get("number.hints_box").attributes["mode"] == "box"
    assert hass.states.get("number.hints_slider").attributes["mode"] == "slider"
    rare = er.async_get(hass).async_get("sensor.hints_rare")
    assert rare.disabled_by is er.RegistryEntryDisabler.INTEGRATION
    for flash, seconds in (("short", 2), ("long", 10)):
        lamp = {"entity_id": "light.hints_lamp", "flash": flash}
        await hass.services.async_call("light", "turn_on", lamp, blocking=True)
        topic, payload = mqtt_mock.async_publish.call_args.args[:2]
        assert topic.endswith("/set/lamp")
        assert payload == f"ON,flash={seconds}"
    # It says what it was told to do, and still takes what the device says
    blind = "switch.hints_blind"
    assert hass.states.get(blind).attributes["assumed_state"]
    await hass.services.async_call("switch", "turn_on", {"entity_id": blind}, blocking=True)
    assert hass.states.get(blind).state == "on"
    async_fire_mqtt_message(hass, "espnow2mqtt/a30203040506/state/blind", "OFF")
    await hass.async_block_till_done()
    assert hass.states.get(blind).state == "off"
