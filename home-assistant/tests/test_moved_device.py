"""A device that was on Wi-Fi with ESPHome, and is on the bridge now."""

import json

from homeassistant.components.sensor import SensorEntity
from homeassistant.config_entries import SOURCE_IGNORE, ConfigFlow
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.setup import async_setup_component
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    MockPlatform,
    mock_config_flow,
    mock_integration,
    mock_platform,
)

from custom_components.espnow2mqtt.diagnostics import async_get_config_entry_diagnostics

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

ADDRESS = dr.format_mac(MAC)


class Temperature(SensorEntity):
    _attr_has_entity_name = True
    _attr_name = "Temp"
    _attr_unique_id = "temp"
    _attr_should_poll = False
    _attr_native_unit_of_measurement = "°C"
    _attr_device_class = "temperature"
    _attr_native_value = 20
    _attr_available = False  # ESPHome doesn't reach the device
    _attr_device_info = dr.DeviceInfo(
        connections={(dr.CONNECTION_NETWORK_MAC, ADDRESS)}, name="Test"
    )


@pytest.fixture
async def esphome(hass, enable_custom_integrations):
    """A device that ESPHome doesn't reach any more, with a sensor and something else."""

    async def async_setup_entry(hass, entry):
        await hass.config_entries.async_forward_entry_setups(entry, ["sensor"])
        return True

    async def async_unload_entry(hass, entry):
        return await hass.config_entries.async_unload_platforms(entry, ["sensor"])

    async def async_setup_platform(hass, entry, async_add_entities):
        async_add_entities([Temperature()])

    mock_integration(
        hass,
        MockModule(
            "esphome",
            async_setup_entry=async_setup_entry,
            async_unload_entry=async_unload_entry,
        ),
    )
    mock_platform(hass, "esphome.sensor", MockPlatform(async_setup_entry=async_setup_platform))
    mock_platform(hass, "esphome.config_flow", None)
    with mock_config_flow("esphome", ConfigFlow):
        esphome = MockConfigEntry(domain="esphome", unique_id=ADDRESS, title="Test")
        esphome.add_to_hass(hass)
        assert await hass.config_entries.async_setup(esphome.entry_id)
        await hass.async_block_till_done()
        old = dr.async_entries_for_config_entry(dr.async_get(hass), esphome.entry_id)[0]
        er.async_get(hass).async_get_or_create(
            "sensor",
            "esphome",
            "signal",
            config_entry=esphome,
            device_id=old.id,
            original_name="WiFi Signal",
            has_entity_name=True,
        )
        yield esphome


@pytest.fixture
async def before(hass, esphome, entry, ready):
    """The same device on the bridge, after somebody has changed a lot on the old one."""
    entities, devices = er.async_get(hass), dr.async_get(hass)
    entities.async_update_entity(
        "sensor.test_temp", name="Outside", icon="mdi:tree", labels={"garden"}, area_id="garden"
    )
    entities.async_update_entity_options(
        "sensor.test_temp", "sensor", {"display_precision": 1, "suggested_display_precision": 2}
    )
    old = dr.async_entries_for_config_entry(devices, esphome.entry_id)[0]
    devices.async_update_device(old.id, name_by_user="Weather", area_id="garden", labels={"new"})
    return old


async def replace(hass, ws, esphome):
    """Do what somebody does on the page and then under ESPHome. Only they remove something there."""
    assert (await ws("keep_entities", mac=MAC))["success"]
    await hass.async_block_till_done()
    assert hass.config_entries.async_entries("esphome") == [esphome]
    await hass.config_entries.async_remove(esphome.entry_id)
    await hass.async_block_till_done(wait_background_tasks=True)


async def test_nothing_is_offered_without_an_old_device(entry, ready, ws):
    assert device(entry)["before"] is None
    answer = await ws("keep_entities", mac=MAC)
    assert answer["error"]["translation_key"] == "nothing_before"


async def test_the_new_device_gets_what_the_old_one_had(hass, before, esphome, entry, send, ws):
    actions = [{"action": "light.turn_on"}]
    trigger = {
        "trigger": "device", "domain": "sensor", "type": "temperature",
        "device_id": before.id, "entity_id": "sensor.test_temp", "above": 1,
    }  # fmt: skip
    rule = {"id": "1", "alias": "Too hot", "triggers": [trigger], "actions": actions}
    assert await async_setup_component(hass, "automation", {"automation": rule})
    await hass.async_block_till_done()
    assert device(entry)["before"] == {
        "waits": False,
        "name": "Weather",
        "kept": ["sensor.test_temp"],
        "gone": ["WiFi Signal"],
        "users": ["Too hot"],
    }

    assert (await ws("keep_entities", mac=MAC))["success"]
    await hass.async_block_till_done()
    # Nothing happens until its owner removes the old one from ESPHome
    assert hass.config_entries.async_entries("esphome") == [esphome]
    assert device(entry)["before"]["waits"]
    entities = er.async_get(hass)
    assert entities.async_get("sensor.test_temp").platform == "esphome"
    await hass.config_entries.async_remove(esphome.entry_id)
    await hass.async_block_till_done(wait_background_tasks=True)
    new = entities.async_get("sensor.test_temp")
    assert (new.platform, new.name, new.icon) == ("mqtt", "Outside", "mdi:tree")
    assert (new.labels, new.area_id) == ({"garden"}, "garden")
    assert new.options["sensor"]["display_precision"] == 1
    assert not entities.async_get("sensor.test_temp_2")
    assert hass.states.get("sensor.test_temp_2") is None

    shown = device(entry)
    assert shown["before"] is None
    moved = dr.async_get(hass).async_get(shown["device_id"])
    assert (moved.name_by_user, moved.area_id, moved.labels) == ("Weather", "garden", {"new"})

    # It still gets the values
    await send(topic=f"{BRIDGE}/availability", payload="online", retain=True)
    await send(topic=f"{BASE}/reachable", payload="online", retain=True)
    await send(topic=f"{BASE}/state/temp", payload="21.5")
    assert hass.states.get("sensor.test_temp").state == "21.5"
    assert (await ws("keep_entities", mac=MAC))["error"]["translation_key"] == "nothing_before"


async def test_diagnostics_have_no_names_of_the_old_device(hass, before, entry):
    text = json.dumps(await async_get_config_entry_diagnostics(hass, entry))
    for private in ("Weather", "test_temp", "WiFi Signal"):
        assert private in json.dumps(device(entry))
        assert private not in text


async def test_a_name_that_somebody_has_just_chosen_stays(hass, before, esphome, entry, ws):
    devices, new = dr.async_get(hass), device(entry)["device_id"]
    devices.async_update_device(new, name_by_user="Terrace")
    await replace(hass, ws, esphome)
    assert devices.async_get(new).name_by_user == "Terrace"
    assert devices.async_get(new).area_id == "garden"  # which it took over


async def test_the_old_one_goes_after_a_restart(hass, before, esphome, entry, ws):
    assert (await ws("keep_entities", mac=MAC))["success"]
    assert await hass.config_entries.async_reload(entry.entry_id)
    await hass.async_block_till_done()
    assert entry.runtime_data._contacts[MAC].replaces_old
    await hass.config_entries.async_remove(esphome.entry_id)
    await hass.async_block_till_done(wait_background_tasks=True)
    new = er.async_get(hass).async_get("sensor.test_temp")
    assert (new.platform, new.name) == ("mqtt", "Outside")
    assert not entry.runtime_data._contacts[MAC].replaces_old


async def test_an_old_one_that_went_while_nothing_looked(hass, before, esphome, entry, ws):
    assert (await ws("keep_entities", mac=MAC))["success"]
    hub = entry.runtime_data
    hub._takes_over.clear()  # as if Home Assistant ran without this integration
    await hass.config_entries.async_remove(esphome.entry_id)
    await hass.async_block_till_done(wait_background_tasks=True)
    hub._plan_takeovers()
    assert not hub._contacts[MAC].replaces_old
    assert er.async_get(hass).async_get("sensor.test_temp_2").platform == "mqtt"


async def test_an_entity_that_somebody_has_turned_off_stays_off(hass, before, esphome, entry, ws):
    entities = er.async_get(hass)
    entities.async_update_entity("sensor.test_temp", disabled_by=er.RegistryEntryDisabler.USER)
    assert device(entry)["before"]["kept"] == ["sensor.test_temp"]
    await replace(hass, ws, esphome)
    assert entities.async_get("sensor.test_temp").platform == "mqtt"
    assert entities.async_get("sensor.test_temp").disabled_by is er.RegistryEntryDisabler.USER


async def test_a_name_that_two_entities_share_is_no_match(hass, before, esphome, entry):
    er.async_get(hass).async_get_or_create(
        "sensor", "esphome", "two", config_entry=esphome, device_id=before.id, original_name="temp"
    )
    assert device(entry)["before"]["kept"] == []
    assert len(device(entry)["before"]["gone"]) == 3


async def test_a_device_that_esphome_reaches_stays_there(hass, before, esphome, entry, ws):
    hass.states.async_set("sensor.test_temp", "20")
    assert device(entry)["before"] is None
    assert not (await ws("keep_entities", mac=MAC))["success"]
    assert hass.config_entries.async_entries("esphome") == [esphome]


async def test_a_device_that_was_ignored_in_esphome(hass, entry, ready):
    MockConfigEntry(domain="esphome", unique_id=ADDRESS, source=SOURCE_IGNORE).add_to_hass(hass)
    assert device(entry)["before"] is None
