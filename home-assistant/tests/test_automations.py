"""Automations that do the same as direct control, and those that could be direct control."""

import json

from homeassistant.components.automation import DATA_COMPONENT
from homeassistant.helpers import entity_registry as er
from homeassistant.setup import async_setup_component
import pytest
from pytest_homeassistant_custom_component.common import MockConfigEntry, async_fire_mqtt_message

from custom_components.espnow2mqtt.const import DOMAIN

BUTTON, LAMP = "a10203040506", "a20203040506"
PRESS = {"trigger": "event.received", "target": {"entity_id": "event.button"}}
PRESSED = {**PRESS, "options": {"event_type": ["press"]}}
MOTION = {"trigger": "state", "entity_id": "binary_sensor.motion", "to": "on"}
HUMID = {"trigger": "numeric_state", "entity_id": "sensor.humidity", "above": 60}


def action(name="light.toggle", entity="light.lamp", **data):
    return {"action": name, "target": {"entity_id": entity}, **({"data": data} if data else {})}


@pytest.fixture
def expected_lingering_timers():
    return True  # Home Assistant's MQTT client keeps a periodic timer


async def send(hass, topic, payload):
    text = payload if isinstance(payload, str) else json.dumps(payload)
    async_fire_mqtt_message(hass, topic, text)
    await hass.async_block_till_done()


async def describe(hass, mac, components):
    named = {
        key: {
            "name": key,
            "unique_id": f"{mac}_{key}",
            "default_entity_id": f"{component['platform']}.{key}",
            **component,
        }
        for key, component in components.items()
    }
    config = {
        "device": {"identifiers": [f"espnow2mqtt_{mac}"], "name": mac},
        "origin": {"name": "espnow2mqtt"},
        "availability_topic": "espnow2mqtt/bridge/availability",
        "components": named,
    }
    await send(hass, f"homeassistant/device/espnow2mqtt_{mac}/config", config)


@pytest.fixture
async def entry(hass, enable_custom_integrations, mqtt_mock, hass_storage):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await send(hass, "espnow2mqtt/bridge/availability", "online")
    await send(hass, "espnow2mqtt/bridge/health", {"max_links": 64, "links_version": 2})
    state = {"state_topic": "s"}
    lamp = {"platform": "light", "schema": "template", "command_topic": "c"}
    lamp |= {"command_on_template": "on", "command_off_template": "off"}
    fan = {"platform": "fan", "command_topic": "c"}
    humidity = {"platform": "sensor", "unit_of_measurement": "%", "device_class": "humidity"}
    await describe(
        hass,
        BUTTON,
        {
            "button": {"platform": "event", "event_types": ["press", "hold"], **state},
            "bell": {"platform": "event", "event_types": ["ring"], **state},
            "motion": {"platform": "binary_sensor", "device_class": "motion", **state},
            "humidity": {**humidity, "state_topic": "humidity"},
            "own": lamp,
        },
    )
    blind = {"platform": "cover", "command_topic": "c", "set_position_topic": "p"}
    blind["position_topic"] = "s"
    await describe(
        hass,
        LAMP,
        {
            "lamp": {**lamp, "brightness_template": "{{ value }}"},
            "fan": fan,
            "blind": blind,
        },
    )
    await send(hass, "humidity", "50")
    return entry


@pytest.fixture
def automate(hass, entry):
    """Make automations, and return what the page gets of them."""

    async def automate(*configs):
        named = [{"id": f"a{i}", "alias": f"A {i}", **c} for i, c in enumerate(configs)]
        assert await async_setup_component(hass, "automation", {"automation": named})
        await hass.async_block_till_done()
        assert len(list(hass.data[DATA_COMPONENT].entities)) == len(configs)
        return seen(entry)

    return automate


def seen(entry):
    (bridge,) = entry.runtime_data.snapshot()["bridges"]
    return bridge["automations"]


def link(when="press", command="TOGGLE", trigger="button", control="lamp"):
    return {
        "source": BUTTON,
        "trigger": trigger,
        "when": when,
        "target": LAMP,
        "control": control,
        "command": command,
    }


@pytest.mark.parametrize(
    ("trigger", "actions", "links"),
    [
        (PRESSED, [action()], [link()]),
        (
            {"trigger": "state", "entity_id": "event.bell", "not_from": "unavailable"},
            [action("homeassistant.toggle")],
            [link("ring", trigger="bell")],
        ),
        (MOTION, [action("light.turn_on")], [link("on", "ON", "motion")]),
        (
            {"trigger": "motion.cleared", "target": {"entity_id": "binary_sensor.motion"}},
            [action("light.turn_off", ["light.lamp"])],
            [link("off", "OFF", "motion")],
        ),
        (
            {**MOTION, "from": "off"},
            [action("light.turn_on", brightness_pct=20)],
            [link("on", "ON,brightness=51", "motion")],
        ),
        (
            HUMID,
            [action("fan.turn_on", "fan.fan")],
            [link("above 60 60", "ON", "humidity", "fan")],
        ),
        (
            {**HUMID, "below": 40.5, "above": None},
            [action("cover.set_cover_position", "cover.blind", position=30)],
            [link("below 40.5 40.5", "position=30", "humidity", "blind")],
        ),
        (
            PRESSED,
            [action("cover.open_cover", "cover.blind"), {**action(), "enabled": False}],
            [link(command="OPEN", control="blind")],
        ),
        (
            # As older versions wrote it
            {"platform": "state", "entity_id": "binary_sensor.motion", "to": "on"},
            [{"service": "light.turn_on", "data": {"entity_id": "light.lamp"}}],
            [link("on", "ON", "motion")],
        ),
        (
            PRESSED,
            [action("homeassistant.turn_off", "light.lamp"), action("fan.turn_off", "fan.fan")],
            [link(command="OFF"), link(command="OFF", control="fan")],
        ),
        (
            PRESSED,
            [{**action(), "data": {}}],
            [link()],
        ),
    ],
)
async def test_what_can_move(automate, trigger, actions, links):
    trigger = {k: v for k, v in trigger.items() if v is not None}
    (seen,) = await automate({"triggers": trigger, "actions": actions})
    assert seen["links"] == links
    assert seen["can_move"]
    assert (seen["entity_id"], seen["name"], seen["hidden"]) == ("automation.a_0", "A 0", [])


NIGHT = {"condition": "sun", "after": "sunset"}


@pytest.mark.parametrize(
    "config",
    [
        {"conditions": NIGHT},
        {"triggers": [PRESSED, MOTION]},
        {"triggers": {**PRESS, "options": {"event_type": ["press", "hold"]}}},
        {"triggers": {"trigger": "state", "entity_id": "event.button"}},
        # Not for a second press
        {
            "triggers": {
                "trigger": "state",
                "entity_id": "event.button",
                "attribute": "event_type",
                "to": "press",
            }
        },
        {"actions": [action(), {"delay": 5}, action("light.turn_off")]},
        {"actions": [action("light.turn_on"), action("fan.turn_off", "fan.fan")]},
        {"actions": action("light.turn_on", transition=3)},
        {"actions": action("light.turn_on", brightness=0)},
        # A light that the bridge doesn't know, and one of the button's own device
        {"actions": action(entity=["light.lamp", "light.other"])},
        {"actions": action(entity=["light.lamp", "light.own"])},
        # A group or a template can be more lights than the ones that the bridge knows
        {"actions": action(entity=["light.lamp", "group.lights"])},
        {"actions": action(entity=["light.lamp", "{{ states('input_text.light') }}"])},
        {
            "actions": {
                "action": "light.toggle",
                "target": {"entity_id": "light.lamp", "device_id": "{{ trigger.id }}"},
            }
        },
        {"actions": [action("light.turn_off"), action("light.turn_off", "all")]},
        {"actions": {**action("light.turn_on"), "data": "{{ {'transition': 3} }}"}},
        # A link can't toggle after a sensor
        {"triggers": MOTION},
    ],
)
async def test_what_does_the_same_and_can_not_move(automate, config):
    (seen,) = await automate({"triggers": PRESSED, "actions": action(), **config})
    assert seen["links"]
    assert not seen["can_move"]


@pytest.mark.parametrize(
    "config",
    [
        {"triggers": {"trigger": "sun", "event": "sunset"}},
        {"triggers": {**MOTION, "for": "00:05:00"}},
        {"triggers": {**MOTION, "entity_id": "binary_sensor.other"}},
        # The condition can be for the other button
        {"triggers": {"trigger": "state", "entity_id": "event.button"}, "conditions": NIGHT},
        {"actions": action("notify.notify", "notify.phone")},
        {"actions": {"action": "{{ 'light.toggle' }}", "target": {"entity_id": "light.lamp"}}},
        {"actions": {"action": "light.toggle", "target": "{{ {'entity_id': 'light.lamp'} }}"}},
        {"actions": {**action(), "enabled": "{{ true }}"}},
        {"initial_state": False},
    ],
)
async def test_what_is_left_alone(automate, config):
    assert await automate({"triggers": PRESSED, "actions": action(), **config}) == []


async def test_what_was_chosen_under_a_device(hass, automate):
    entities = er.async_get(hass)
    motion, lamp = entities.async_get("binary_sensor.motion"), entities.async_get("light.lamp")
    humidity = entities.async_get("sensor.humidity")
    turn_on = {"device_id": lamp.device_id, "domain": "light", "entity_id": lamp.id}
    trigger = {"trigger": "device", "device_id": motion.device_id}
    moved = await automate(
        {
            "triggers": {
                **trigger,
                "domain": "binary_sensor",
                "type": "motion",
                "entity_id": motion.id,
            },
            "actions": {**turn_on, "type": "turn_on"},
        },
        {
            "triggers": {
                **trigger,
                "domain": "sensor",
                "type": "humidity",
                "above": 60,
                "entity_id": humidity.id,
            },
            "actions": {"action": "light.turn_on", "target": {"device_id": lamp.device_id}},
        },
    )
    assert [m["links"] for m in moved] == [
        [link("on", "ON", "motion")],
        [link("above 60 60", "ON", "humidity")],
    ]
    assert all(m["can_move"] for m in moved)


async def test_a_limit_in_another_unit_can_not_move(hass, automate):
    config = {"triggers": HUMID, "actions": action("light.turn_on")}
    hass.states.async_set("sensor.humidity", "50", {"unit_of_measurement": "g/m³"})
    (seen,) = await automate(config)
    assert seen["links"]
    assert not seen["can_move"]


async def test_an_older_bridge_gets_no_offer_that_it_can_not_do(hass, entry, automate):
    await automate(
        {"triggers": PRESSED, "actions": action()},
        {"triggers": MOTION, "actions": action("light.turn_on")},
    )
    await send(hass, "espnow2mqtt/bridge/health", {"max_links": 64})
    assert [a["can_move"] for a in seen(entry)] == [True, False]
    await send(hass, "espnow2mqtt/bridge/health", {})
    assert seen(entry) == []


async def test_the_page_follows_the_automations(hass, entry, automate, hass_ws_client):
    before = await automate({"triggers": PRESSED, "actions": action()})
    client = await hass_ws_client(hass)

    async def hide(hidden, about="move"):
        message = {"entity_id": "automation.a_0", "about": about, "hidden": hidden}
        await client.send_json_auto_id({"type": f"{DOMAIN}/hide_automation", **message})
        assert (await client.receive_json())["success"]

    await hide(True)
    await hide(True, "a link")
    assert seen(entry)[0]["hidden"] == ["move", "a link"]
    await hide(False)
    assert seen(entry)[0]["hidden"] == ["a link"]
    await hide(False, "a link")
    assert seen(entry) == before

    target = {"entity_id": "automation.a_0"}
    await hass.services.async_call("automation", "turn_off", target, blocking=True)
    await hass.async_block_till_done()
    assert seen(entry) == []
    await hass.services.async_call("automation", "turn_on", target, blocking=True)
    await hass.async_block_till_done()
    assert seen(entry) == before

    entity = er.async_get(hass)
    entity.async_update_entity("light.lamp", new_entity_id="light.desk")
    await hass.async_block_till_done()
    assert seen(entry) == []  # the automation has the old one


async def test_what_is_hidden_stays_hidden(hass, entry, automate, hass_storage):
    await automate({"triggers": PRESSED, "actions": action()})
    automations = entry.runtime_data.automations
    automations._hidden["gone"] = ["move"]
    await automations.async_hide("automation.a_0", "move", hidden=True)
    await automations.async_hide("automation.unknown", "move", hidden=True)
    assert hass_storage[f"{DOMAIN}.automations"]["data"] == {"a0": ["move"]}
    assert await hass.config_entries.async_reload(entry.entry_id)
    await hass.async_block_till_done()
    assert entry.runtime_data.automations._hidden == {"a0": ["move"]}
