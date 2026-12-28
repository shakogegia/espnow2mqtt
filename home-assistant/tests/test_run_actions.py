"""Actions of a device with values, each as an action of Home Assistant."""

import json
import os
import subprocess

from homeassistant.exceptions import HomeAssistantError, ServiceNotFound
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers.service import async_get_cached_service_description
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
)
import voluptuous as vol

from custom_components.espnow2mqtt.const import DOMAIN

MAC = "a20203040506"
ACTIONS = f"espnow2mqtt/{MAC}/actions"
SET = f"espnow2mqtt/{MAC}/set"
ONLINE = "espnow2mqtt/bridge/availability"


@pytest.fixture(autouse=True)
def custom_integrations(enable_custom_integrations):
    pass


def dumped():
    out = subprocess.run([os.environ["DUMP_MESSAGES"]], check=True, capture_output=True, text=True)
    return [line.split("\t") for line in out.stdout.splitlines()]


async def say(hass, topic, payload):
    async_fire_mqtt_message(
        hass, topic, payload if isinstance(payload, str) else json.dumps(payload)
    )
    await hass.async_block_till_done()


@pytest.fixture
async def entry(hass, mqtt_mock):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    return entry


@pytest.fixture
async def types(hass, entry):
    """The device with every type, as the bridge announces it."""
    for name, topic, payload in dumped():
        if name in ("bridge", "types"):
            await say(hass, topic, payload)
    await say(hass, ONLINE, "online")


def sent(mqtt_mock):
    out = [
        (call.args[0], json.loads(call.args[1]))
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0].startswith(SET)
    ]
    mqtt_mock.async_publish.reset_mock()
    return out


async def test_the_bridge_names_the_actions_of_a_device(hass, mqtt_mock, types):
    assert hass.services.has_service(DOMAIN, "types_show")
    await hass.services.async_call(
        DOMAIN, "types_show", {"line": "Hello", "seconds": 5}, blocking=True
    )
    assert sent(mqtt_mock) == [(f"{SET}/show", {"line": "Hello", "seconds": 5})]

    described = async_get_cached_service_description(hass, DOMAIN, "types_show")
    assert described["name"] == "Types: show"
    assert described["fields"]["line"] == {
        "name": "line",
        "required": True,
        "selector": {"text": {}},
    }
    assert described["fields"]["seconds"]["selector"] == {"number": {"mode": "box", "step": 1}}


async def test_values_have_their_types(hass, mqtt_mock, types):
    await say(
        hass, ACTIONS, {"set": {"on": "bool", "level": "float", "count": "int", "note": "string"}}
    )
    call = hass.services.async_call
    # What a template gives is a text
    await call(
        DOMAIN, "types_set", {"on": "true", "level": "0.5", "count": "-3", "note": 7}, blocking=True
    )
    await call(
        DOMAIN, "types_set", {"on": False, "level": 2, "count": 4.0, "note": ""}, blocking=True
    )
    assert sent(mqtt_mock) == [
        (f"{SET}/set", {"on": True, "level": 0.5, "count": -3, "note": "7"}),
        (f"{SET}/set", {"on": False, "level": 2.0, "count": 4, "note": ""}),
    ]
    good = {"on": True, "level": 1, "count": 1, "note": "x"}
    for wrong in (
        {"count": 1.5},
        {"count": "many"},
        {"count": 2**31},
        {"count": True},
        {"level": "high"},
        {"level": "nan"},
        {"on": "perhaps"},
        {"more": 1},
    ):
        with pytest.raises(vol.Invalid):
            await call(DOMAIN, "types_set", {**good, **wrong}, blocking=True)
    with pytest.raises(vol.Invalid):
        await call(DOMAIN, "types_set", {"on": True}, blocking=True)
    assert sent(mqtt_mock) == []


async def test_a_text_takes_no_more_room_than_it_has_to(hass, mqtt_mock, types):
    await say(hass, ACTIONS, {"show": {"line": "string"}})

    async def show(line):
        await hass.services.async_call(DOMAIN, "types_show", {"line": line}, blocking=True)

    line = "გამარჯობა 😀"
    await show(line)
    calls = [
        c.args[1] for c in mqtt_mock.async_publish.call_args_list if c.args[0] == f"{SET}/show"
    ]
    assert calls == [f'{{"line":"{line}"}}']
    # The bridge would only write it to its log
    room = 1980 - len('{"line":""}')
    await show("x" * room)
    mqtt_mock.async_publish.reset_mock()
    for long in ("x" * (room + 1), "გ" * 700):
        with pytest.raises(HomeAssistantError) as err:
            await show(long)
        assert err.value.translation_key == "values_too_long"
    assert sent(mqtt_mock) == []


async def test_an_action_says_that_the_bridge_is_offline(hass, mqtt_mock, types):
    await say(hass, ONLINE, "offline")
    with pytest.raises(HomeAssistantError) as err:
        await hass.services.async_call(
            DOMAIN, "types_show", {"line": "Hello", "seconds": 5}, blocking=True
        )
    assert err.value.translation_key == "bridge_offline"
    assert sent(mqtt_mock) == []


async def test_actions_come_and_go_with_the_device(hass, mqtt_mock, types):
    await say(hass, ACTIONS, {"beep": {}, "show": {"line": "string"}})
    await hass.services.async_call(DOMAIN, "types_beep", {}, blocking=True)
    assert sent(mqtt_mock) == [(f"{SET}/beep", {})]
    # One value fewer than before
    await hass.services.async_call(DOMAIN, "types_show", {"line": "Hi"}, blocking=True)
    assert sent(mqtt_mock) == [(f"{SET}/show", {"line": "Hi"})]

    await say(hass, ACTIONS, {"beep": {}})
    assert not hass.services.has_service(DOMAIN, "types_show")
    await say(hass, ACTIONS, "")
    assert not hass.services.has_service(DOMAIN, "types_beep")
    with pytest.raises(ServiceNotFound):
        await hass.services.async_call(DOMAIN, "types_beep", {}, blocking=True)


async def test_the_actions_can_come_before_the_device(hass, mqtt_mock, entry):
    await say(hass, ACTIONS, {"show": {"line": "string"}})
    assert not hass.services.async_services_for_domain(DOMAIN)
    for name, topic, payload in dumped():
        if name in ("bridge", "types") and topic != ACTIONS:
            await say(hass, topic, payload)
    assert hass.services.has_service(DOMAIN, "types_show")


async def test_an_action_has_the_name_that_the_person_gave_the_device(hass, mqtt_mock, types):
    registry = dr.async_get(hass)
    owner = hass.config_entries.async_entries("mqtt")[0].entry_id
    device = registry.async_get_device_by_identifier(("mqtt", f"espnow2mqtt_{MAC}"), owner)
    registry.async_update_device(device.id, name_by_user="Hall display")
    await hass.async_block_till_done()
    assert not hass.services.has_service(DOMAIN, "types_show")
    await hass.services.async_call(
        DOMAIN, "hall_display_show", {"line": "Hello", "seconds": 5}, blocking=True
    )
    assert sent(mqtt_mock) == [(f"{SET}/show", {"line": "Hello", "seconds": 5})]


async def test_a_new_device_does_not_take_the_action_of_an_older_one(hass, mqtt_mock, types):
    """The first of two devices with the same name keeps its action, whatever their addresses are."""
    other = "a00000000001"
    for name, topic, payload in dumped():
        if name == "types":
            await say(hass, topic.replace(MAC, other), payload.replace(MAC, other))
    values = {"line": "Hello", "seconds": 5}
    await hass.services.async_call(DOMAIN, "types_show", values, blocking=True)
    assert sent(mqtt_mock) == [(f"{SET}/show", values)]
    await hass.services.async_call(DOMAIN, "types_show_000001", values, blocking=True)
    assert mqtt_mock.async_publish.call_args.args[0] == f"espnow2mqtt/{other}/set/show"


async def test_what_a_bridge_can_not_have_said_is_left_out(hass, mqtt_mock, types):
    for payload in ("[1]", "{", '"show"'):
        await say(hass, ACTIONS, payload)
        assert not hass.services.async_services_for_domain(DOMAIN)
    await say(
        hass,
        ACTIONS,
        {
            "Show": {},
            "list": {"lines": "string[]"},
            "odd": {"a b": "int"},
            "plain": "x",
            "fine": {},
        },
    )
    assert set(hass.services.async_services_for_domain(DOMAIN)) == {"types_fine"}


async def test_the_actions_go_when_the_integration_is_unloaded(hass, mqtt_mock, types, entry):
    assert hass.services.has_service(DOMAIN, "types_show")
    assert await hass.config_entries.async_unload(entry.entry_id)
    await hass.async_block_till_done()
    assert not hass.services.async_services_for_domain(DOMAIN)
