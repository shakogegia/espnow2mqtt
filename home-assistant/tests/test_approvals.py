"""What a device may do in Home Assistant, and who decides that."""

import asyncio
import json
from types import SimpleNamespace

from homeassistant.components import persistent_notification
from homeassistant.components.automation import DATA_COMPONENT
from homeassistant.components.mqtt.const import MQTT_CONNECTION_STATE
from homeassistant.components.persistent_notification import DOMAIN as NOTIFICATIONS
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.setup import async_setup_component
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_capture_events,
    async_fire_mqtt_message,
    async_mock_service,
)

from custom_components.espnow2mqtt.approvals import MAX_WAITING_ACTIONS
from custom_components.espnow2mqtt.const import DOMAIN

MAC = "a10203040506"
BASE = f"espnow2mqtt/{MAC}"
CONFIG = f"homeassistant/device/espnow2mqtt_{MAC}/config"
TOGGLE = ["action", "light.toggle", "light.desk"]


@pytest.fixture
async def entry(hass, enable_custom_integrations, mqtt_mock, hass_storage):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await describe(hass)
    return entry


@pytest.fixture
def toggles(hass):
    return async_mock_service(hass, "light", "toggle")


async def send(hass, topic, payload, retain=False):
    text = payload if isinstance(payload, str) else json.dumps(payload)
    async_fire_mqtt_message(hass, topic, text, retain=retain)
    await hass.async_block_till_done()


async def describe(hass):
    await send(hass, CONFIG, {"device": {"name": "Button"}, "components": {}})


async def call(hass, action="light.toggle", entity="light.desk", data=""):
    await send(hass, f"{BASE}/call", {"action": action, "entity_id": entity, "data": data})


async def decide(hass, entry, request, allowed):
    await entry.runtime_data.async_decide(MAC, tuple(request), allowed)
    await hass.async_block_till_done()


def device(entry):
    (only,) = entry.runtime_data.snapshot()["devices"]
    return json.loads(json.dumps(only))


def results(entry):
    log = entry.runtime_data.snapshot()["activity"]
    return [a["result"] for a in log if a["type"] == "call"]


def shared(mqtt_mock):
    """Return the shared states on the broker."""
    broker = {}
    for published in mqtt_mock.async_publish.call_args_list:
        topic, payload, _, retain = published.args[:4]
        if topic.startswith("statestream/"):
            assert retain
            broker[topic.removeprefix("statestream/")] = payload
    return {topic: payload for topic, payload in broker.items() if payload}


def may_read(mqtt_mock, mac=MAC):
    """Return what the broker has for the bridge about a device, or None."""
    topic = f"espnow2mqtt/{mac}/may_read"
    calls = [c.args for c in mqtt_mock.async_publish.call_args_list if c.args[0] == topic]
    assert all(retain for _, _, _, retain, *_ in calls)
    return calls[-1][1] if calls else None


# Actions


async def test_an_action_runs_only_after_a_person_allowed_it(hass, entry, toggles):
    await call(hass)
    await call(hass)
    assert toggles == []
    assert device(entry)["requests"] == [TOGGLE]

    await decide(hass, entry, TOGGLE, True)
    assert toggles == []  # an old press must not act late
    assert device(entry)["requests"] == []
    await call(hass, data='{"transition": 2, "x": "{{ 1 + 1 }}"}')
    assert toggles[0].data == {"entity_id": "light.desk", "transition": 2, "x": "{{ 1 + 1 }}"}

    # Only this entity
    await call(hass, entity="light.shelf")
    assert len(toggles) == 1
    assert results(entry) == ["asked", "asked", "ran", "asked"]


async def test_a_refused_action_is_not_asked_again(hass, entry, toggles):
    await call(hass)
    await decide(hass, entry, TOGGLE, False)
    await call(hass)
    assert device(entry)["requests"] == []
    assert device(entry)["decisions"] == [[TOGGLE, False]]
    await decide(hass, entry, TOGGLE, None)
    await call(hass)
    assert device(entry)["requests"] == [TOGGLE]
    assert toggles == []


async def test_an_action_without_an_entity(hass, entry):
    bells = async_mock_service(hass, "script", "bell")
    await decide(hass, entry, ["action", "script.bell", ""], True)
    await call(hass, "script.bell", "")
    assert bells[0].data == {}


@pytest.mark.parametrize(
    "payload",
    [
        {"data": '{"entity_id": "light.kitchen"}'},
        {"data": '{"area_id": "kitchen"}'},
        {"data": '{"target": {}}'},
        {"data": "[1]"},
        {"data": "not json"},
        {"data": 5},
        {"entity_id": "all"},
        {"entity_id": ["light.desk"]},
        {"entity_id": "light.desk, light.kitchen"},
        {"action": "light"},
        {"action": None},
    ],
)
async def test_what_can_not_be_allowed(hass, entry, toggles, payload):
    await decide(hass, entry, TOGGLE, True)
    message = {"action": "light.toggle", "entity_id": "light.desk", "data": "", **payload}
    await send(hass, f"{BASE}/call", message)
    assert toggles == []
    assert device(entry)["requests"] == []
    assert results(entry) == ["invalid"]


@pytest.mark.parametrize(
    "data",
    [
        {"entity_id": "lock.front"},
        {"door_entity_ids": ["lock.front"]},
        {"entities": {"lock.front": "unlocked"}},
        {"add_entities": ["lock.front"]},
        {"steps": [{"door_targets": ["lock.front"]}]},
        {"steps": [{"target": {"area_id": "hall"}}]},
    ],
)
async def test_an_action_without_an_entity_can_not_name_one_in_its_data(hass, entry, data):
    scripts = async_mock_service(hass, "script", "good_night")
    await decide(hass, entry, ["action", "script.good_night", ""], True)
    await call(hass, "script.good_night", "", json.dumps(data))
    assert scripts == []
    assert results(entry) == ["invalid"]


async def test_other_data_reaches_an_action_without_an_entity(hass, entry):
    messages = async_mock_service(hass, "notify", "phone")
    await decide(hass, entry, ["action", "notify.phone", ""], True)
    data = {"message": "entity_id: lock.front", "data": {"tag": "door", "actions": [{"a": "OPEN"}]}}
    await call(hass, "notify.phone", "", json.dumps(data))
    assert [message.data for message in messages] == [data]


async def test_a_retained_call_never_runs(hass, entry, toggles):
    await decide(hass, entry, TOGGLE, True)
    message = {"action": "light.toggle", "entity_id": "light.desk", "data": ""}
    await send(hass, f"{BASE}/call", message, retain=True)
    assert toggles == []


async def test_a_device_can_not_flood_the_page(hass, entry, toggles):
    for i in range(MAX_WAITING_ACTIONS + 5):
        await call(hass, entity=f"light.l{i}")
    await call(hass, "nothing.here")
    assert len(device(entry)["requests"]) == MAX_WAITING_ACTIONS
    assert results(entry)[-1] == "missing"


async def test_an_action_that_fails(hass, entry):
    async def fail(_):
        raise RuntimeError("no")

    hass.services.async_register("script", "bad", fail)
    await decide(hass, entry, ["action", "script.bad", ""], True)
    await call(hass, "script.bad", "")
    assert results(entry) == ["failed"]


# Events

RING = ["action", "homeassistant.event", "esphome.doorbell"]


async def ring(hass, event="esphome.doorbell", data='{"door": "front", "device_id": "mine"}'):
    await call(hass, action="homeassistant.event", entity=event, data=data)


async def test_a_device_fires_an_event_after_a_person_allowed_it(hass, entry):
    events = async_capture_events(hass, "esphome.doorbell")
    await ring(hass)
    assert events == []
    assert device(entry)["requests"] == [RING]

    await decide(hass, entry, RING, True)
    assert events == []  # an old press must not act late
    await ring(hass)
    assert [event.data for event in events] == [{"door": "front", "device_id": None}]

    # As with ESPHome on Wi-Fi, the event says which device it was, whatever the device says
    sensor = {"platform": "sensor", "unique_id": f"{MAC}_t", "state_topic": f"{BASE}/state/t"}
    described = {
        "device": {"name": "Button", "identifiers": [f"espnow2mqtt_{MAC}"]},
        "origin": {"name": "espnow2mqtt"},
        "components": {"t": sensor},
    }
    await send(hass, CONFIG, described)
    await ring(hass)
    known = dr.async_get(hass).async_get_device_by_identifier(
        ("mqtt", f"espnow2mqtt_{MAC}"), hass.config_entries.async_entries("mqtt")[0].entry_id
    )
    assert known is not None
    assert events[1].data == {"door": "front", "device_id": known.id}

    # Each event needs its own yes
    others = async_capture_events(hass, "esphome.alarm")
    await ring(hass, event="esphome.alarm", data="")
    assert others == []
    assert results(entry) == ["asked", "ran", "ran", "asked"]


async def test_a_refused_event_stays_quiet(hass, entry):
    events = async_capture_events(hass, "esphome.doorbell")
    await ring(hass)
    await decide(hass, entry, RING, False)
    await ring(hass)
    assert events == []
    assert results(entry) == ["asked", "refused"]


@pytest.mark.parametrize(
    "event", ["", "homeassistant.stop", "state_changed.x", "call_service.light", "esphome.Door"]
)
async def test_a_device_fires_only_events_of_esphome(hass, entry, event):
    await ring(hass, event=event)
    assert device(entry)["requests"] == []
    assert results(entry) == ["invalid"]


async def test_an_event_does_not_wait_for_the_blueprint(hass, entry):
    """The automation from the blueprint can't fire an event, so it doesn't take this."""
    events = async_capture_events(hass, "esphome.doorbell")
    config = {
        "use_blueprint": {"path": "espnow2mqtt/device_actions.yaml", "input": {"device_mac": MAC}}
    }
    hass.data[DATA_COMPONENT] = SimpleNamespace(
        entities=[SimpleNamespace(is_on=True, raw_config=config)]
    )
    await decide(hass, entry, RING, True)
    await ring(hass)
    del hass.data[DATA_COMPONENT]
    assert len(events) == 1
    assert results(entry) == ["ran"]


async def test_an_automation_from_the_blueprint_comes_first(hass, entry, toggles, monkeypatch):
    await decide(hass, entry, TOGGLE, True)
    config = {
        "use_blueprint": {"path": "espnow2mqtt/device_actions.yaml", "input": {"device_mac": MAC}}
    }
    served = SimpleNamespace(is_on=True, raw_config=config)
    hass.data[DATA_COMPONENT] = SimpleNamespace(
        entities=[SimpleNamespace(is_on=True, raw_config=None), served]
    )
    await call(hass)
    assert toggles == []
    served.is_on = False
    await call(hass)
    assert len(toggles) == 1
    del hass.data[DATA_COMPONENT]
    assert results(entry) == ["blueprint", "ran"]


# Templates


def templated(templates, variables=None, **data):
    return json.dumps({**data, "data_template": [templates, variables or {}]})


async def test_home_assistant_fills_in_the_templates_of_a_call(hass, entry):
    calls = async_mock_service(hass, "notify", "phone")
    request = ["action", "notify.phone", ""]
    data = templated(
        {"message": "It is {{ humidity | round(1) }} % in the {{ room }}", "level": "{{ level }}"},
        {"humidity": 45.26, "room": "hall", "level": 3},
        title="Air",
    )
    await call(hass, "notify.phone", "", data)
    assert calls == []
    await decide(hass, entry, request, True)
    await call(hass, "notify.phone", "", data)
    # A template that is a number alone gives a number, as with ESPHome on Wi-Fi
    assert [dict(call.data) for call in calls] == [
        {"title": "Air", "message": "It is 45.3 % in the hall", "level": 3}
    ]
    assert results(entry) == ["asked", "ran"]


async def test_a_template_of_a_device_reads_no_states(hass, entry):
    calls = async_mock_service(hass, "notify", "phone")
    hass.states.async_set("lock.front_door", "locked", {"code": "1234"})
    await decide(hass, entry, ["action", "notify.phone", ""], True)
    for template in (
        "{{ states('lock.front_door') }}",
        "{{ state_attr('lock.front_door', 'code') }}",
        "{{ states.lock.front_door.state }}",
        "{{ is_state('lock.front_door', 'locked') }}",
        "{{ 1 / 0 }}",
        "{{ open",
    ):
        await call(hass, "notify.phone", "", templated({"message": template}))
    assert calls == []
    assert set(results(entry)) == {"failed"}


@pytest.mark.parametrize(
    "templates",
    [
        {"message": "x"},
        [{"message": "x"}],
        [{"message": 1}, {}],
        [{"message": "x"}, []],
        [{"entity_id": "light.{{ name }}"}, {"name": "hall"}],
        [{"area_id": "{{ name }}"}, {"name": "hall"}],
    ],
)
async def test_templates_in_another_form_are_refused(hass, entry, templates):
    calls = async_mock_service(hass, "light", "toggle")
    await decide(hass, entry, ["action", "light.toggle", "light.desk"], True)
    await call(hass, data=json.dumps({"data_template": templates}))
    assert calls == []
    assert results(entry) == ["invalid"]


@pytest.mark.parametrize(
    "templates",
    [
        [{"entities": "{{ room }}"}, {"room": "hall"}],
        [{"more": "{{ room }}"}, {"room": {"entity_id": "light.hall"}}],
    ],
)
async def test_a_template_names_no_target_that_nobody_allowed(hass, entry, templates):
    """As without a template: an action without an entity must not get one in its data."""
    calls = async_mock_service(hass, "notify", "phone")
    await decide(hass, entry, ["action", "notify.phone", ""], True)
    await call(hass, "notify.phone", "", json.dumps({"data_template": templates}))
    assert calls == []
    assert results(entry) == ["invalid"]


async def test_an_event_takes_templates_too(hass, entry):
    events = async_capture_events(hass, "esphome.doorbell")
    await decide(hass, entry, RING, True)
    await ring(hass, data=templated({"times": "{{ presses + 1 }}"}, {"presses": 1}, door="front"))
    assert [event.data for event in events] == [{"door": "front", "times": 2, "device_id": None}]


# States


async def test_states_are_shared_only_after_a_person_allowed_it(hass, entry, mqtt_mock):
    hass.states.async_set("light.desk", "on", {"brightness": 128, "name": "Désk"})
    await send(
        hass,
        f"{BASE}/watch",
        ["light.desk", "light.desk#brightness", "bridge.time", "../x", 5],
        True,
    )
    state, brightness = ["state", "light.desk", ""], ["state", "light.desk", "brightness"]
    assert device(entry)["requests"] == [state, brightness]
    assert shared(mqtt_mock) == {}

    await decide(hass, entry, brightness, True)
    assert shared(mqtt_mock) == {"light/desk/brightness": "128"}
    await decide(hass, entry, state, True)
    assert device(entry)["requests"] == []
    hass.states.async_set("light.desk", "off", {})
    await hass.async_block_till_done()
    assert shared(mqtt_mock) == {"light/desk/state": "off"}

    await decide(hass, entry, state, False)
    assert shared(mqtt_mock) == {}


async def test_states_are_shared_again_when_the_broker_was_away(hass, entry, mqtt_mock):
    hass.states.async_set("light.desk", "on")
    await decide(hass, entry, ["state", "light.desk", ""], True)
    mqtt_mock.async_publish.reset_mock()
    # It may have lost what it kept
    async_dispatcher_send(hass, MQTT_CONNECTION_STATE, True)
    await hass.async_block_till_done()
    assert shared(mqtt_mock) == {"light/desk/state": "on"}


@pytest.mark.parametrize("payload", ["not json", "{}", "5", ""])
async def test_a_list_of_states_that_makes_no_sense(hass, entry, payload):
    await send(hass, f"{BASE}/watch", payload, True)
    assert device(entry)["requests"] == []


async def test_the_format_is_the_one_of_mqtt_statestream(hass, entry, mqtt_mock):
    attributes = {"text": "é", "list": [1, 2], "none": None, "number": 1.5}
    for name in ("", *attributes):
        await decide(hass, entry, ["state", "sensor.a", name], True)
    hass.states.async_set("sensor.a", "on", attributes)
    await hass.async_block_till_done()
    ours = shared(mqtt_mock)

    mqtt_mock.async_publish.reset_mock()
    assert await async_setup_component(
        hass, "mqtt_statestream", {"mqtt_statestream": {"base_topic": "statestream",
                                                        "publish_attributes": True}}
    )  # fmt: skip
    await hass.async_block_till_done()
    hass.states.async_set("sensor.a", "on", attributes, force_update=True)
    await hass.async_block_till_done()
    assert len(ours) == 5
    assert shared(mqtt_mock) == ours


async def test_the_bridge_knows_which_device_may_read_what(hass, entry, mqtt_mock):
    other, mark, new = "a10203040507", "0123456789abcdef", "fedcba9876543210"
    owner = f"3485180d0e0f 7 {mark}"
    await decide(hass, entry, ["state", "sun.sun", ""], True)
    assert may_read(mqtt_mock) is None  # no bridge has said for which key

    # Also for a device that may read nothing, before it asks for the first time
    await send(hass, f"{BASE}/owner", owner, retain=True)
    await send(hass, f"espnow2mqtt/{other}/owner", owner, retain=True)
    assert may_read(mqtt_mock) == f"{mark} sun.sun"
    assert may_read(mqtt_mock, other) == mark

    await decide(hass, entry, ["state", "light.desk", "brightness"], True)
    await decide(hass, entry, ["state", "light.shelf", ""], False)
    await decide(hass, entry, TOGGLE, True)
    assert may_read(mqtt_mock) == f"{mark} light.desk#brightness sun.sun"
    await decide(hass, entry, ["state", "light.desk", "brightness"], None)
    assert may_read(mqtt_mock) == f"{mark} sun.sun"
    assert may_read(mqtt_mock, other) == mark

    # The broker may have lost it
    mqtt_mock.async_publish.reset_mock()
    async_dispatcher_send(hass, MQTT_CONNECTION_STATE, True)
    await hass.async_block_till_done()
    assert may_read(mqtt_mock) == f"{mark} sun.sun"

    # Something else has paired under this address
    await send(hass, f"{BASE}/owner", f"3485180d0e0f 7 {new}")
    assert may_read(mqtt_mock) == new

    await send(hass, CONFIG, "")
    assert may_read(mqtt_mock) == ""
    assert may_read(mqtt_mock, other) == mark
    assert await hass.config_entries.async_remove(entry.entry_id)
    await hass.async_block_till_done()
    assert may_read(mqtt_mock, other) == ""


async def test_what_a_device_watches_comes_first(hass, entry, mqtt_mock):
    await send(hass, f"{BASE}/owner", "3485180d0e0f 7 0123456789abcdef", retain=True)
    for number in range(33):
        await decide(hass, entry, ["state", f"sensor.s{number:02}", ""], True)
    # A list has as many as a device can watch
    assert may_read(mqtt_mock).split()[1:] == [f"sensor.s{n:02}" for n in range(32)]
    await send(hass, f"{BASE}/watch", ["sensor.s32"], True)
    assert may_read(mqtt_mock).split()[1:3] == ["sensor.s32", "sensor.s00"]


async def test_with_mqtt_statestream_every_device_reads_everything(hass, entry, mqtt_mock):
    await send(hass, f"{BASE}/owner", "3485180d0e0f 7 0123456789abcdef", retain=True)
    assert may_read(mqtt_mock) == "0123456789abcdef"
    hass.config.components.add("mqtt_statestream")
    assert await hass.config_entries.async_reload(entry.entry_id)
    await hass.async_block_till_done()
    assert may_read(mqtt_mock) == ""


async def test_decisions_survive_a_restart(hass, entry, mqtt_mock, toggles):
    hass.states.async_set("sun.sun", "above_horizon")
    await decide(hass, entry, TOGGLE, True)
    await decide(hass, entry, ["state", "sun.sun", ""], True)
    mqtt_mock.async_publish.reset_mock()
    assert await hass.config_entries.async_reload(entry.entry_id)
    await describe(hass)
    assert shared(mqtt_mock) == {"sun/sun/state": "above_horizon"}
    await call(hass)
    assert len(toggles) == 1


async def test_forget_takes_the_permissions_away(hass, entry, mqtt_mock, toggles):
    hass.states.async_set("sun.sun", "above_horizon")
    await decide(hass, entry, TOGGLE, True)
    await decide(hass, entry, ["state", "sun.sun", ""], True)
    await send(hass, CONFIG, "")
    assert shared(mqtt_mock) == {}
    await describe(hass)
    assert device(entry)["decisions"] == []
    await call(hass)
    assert toggles == []


async def test_a_permission_is_for_the_device_with_the_key(hass, entry, mqtt_mock, toggles):
    owner, bridge, other = f"{BASE}/owner", "3485180d0e0f", "3485180d0eff"
    hass.states.async_set("sun.sun", "above_horizon")
    # Decided before the integration knew about keys
    await decide(hass, entry, TOGGLE, True)
    await decide(hass, entry, ["state", "sun.sun", ""], True)
    await send(hass, owner, f"{bridge} 7 0123456789abcdef", retain=True)
    await call(hass)
    assert len(toggles) == 1

    # A new bridge with the backup has the same key, and garbage is not a new one
    await send(hass, owner, f"{other} 65543 0123456789abcdef", retain=True)
    for text in ("again", "", f"{other} 9 x", f"{other} 9 0123456789ABCDEF"):
        await send(hass, owner, text)
    assert await hass.config_entries.async_reload(entry.entry_id)
    await describe(hass)
    await call(hass)
    assert len(toggles) == 2
    assert shared(mqtt_mock) == {"sun/sun/state": "above_horizon"}

    # Now something else has paired with the address of the device
    await send(hass, owner, f"{other} 65543 fedcba9876543210", retain=True)
    await call(hass)
    assert len(toggles) == 2
    assert device(entry)["requests"] == [TOGGLE]
    assert device(entry)["decisions"] == []
    assert shared(mqtt_mock) == {}


# The page and the notification


async def test_a_name_in_the_notification_is_only_text(hass, entry, toggles):
    name = "[Click](https://example.com)\n# ![x](http://a.b/c)"
    await send(hass, CONFIG, {"device": {"name": name}, "components": {}})
    await call(hass)
    await asyncio.sleep(0.15)
    await hass.async_block_till_done()
    (notification,) = hass.data[NOTIFICATIONS].values()
    text = notification["message"]
    assert text.startswith(r"\[Click\]\(https\:\/\/example\.com\) \# \!\[x\]\(")
    assert text.count("](") == 1  # the link to the page


async def test_one_notification_while_something_waits(hass, entry, toggles):
    async def settled():
        await asyncio.sleep(0.15)
        await hass.async_block_till_done()
        return list(hass.data[NOTIFICATIONS])

    await call(hass)
    await call(hass, entity="light.shelf")
    assert await settled() == ["espnow2mqtt_requests"]
    for entity in ("light.desk", "light.shelf"):
        await decide(hass, entry, ["action", "light.toggle", entity], False)
    assert await settled() == []


async def test_a_dismissed_notification_stays_away_until_something_new_waits(hass, entry, toggles):
    async def settled():
        await asyncio.sleep(0.15)
        await hass.async_block_till_done()
        return list(hass.data[NOTIFICATIONS])

    await call(hass)
    assert await settled() == ["espnow2mqtt_requests"]
    persistent_notification.async_dismiss(hass, "espnow2mqtt_requests")
    await send(hass, f"{BASE}/diagnostics", {"rssi": -50, "loss": 0})
    await call(hass)
    assert await settled() == []
    await call(hass, entity="light.shelf")
    assert await settled() == ["espnow2mqtt_requests"]

    # Actions that wait are not kept over a reload
    assert await hass.config_entries.async_reload(entry.entry_id)
    await describe(hass)
    assert await settled() == []


async def test_the_page_decides(hass, entry, hass_ws_client, hass_read_only_access_token):
    message = {"type": f"{DOMAIN}/decide", "mac": MAC, "request": TOGGLE, "allowed": True}

    async def ask(client, **more):
        await client.send_json_auto_id({**message, **more})
        return await client.receive_json()

    reader = await hass_ws_client(hass, hass_read_only_access_token)
    assert (await ask(reader))["error"]["code"] == "unauthorized"
    assert device(entry)["decisions"] == []

    admin = await hass_ws_client(hass)
    for request in (["action", "light", ""], ["other", "a.b", ""], ["state", "a.b", "#"], "x"):
        assert (await ask(admin, request=request))["error"]["code"] == "invalid_format"
    assert (await ask(admin))["success"]
    assert device(entry)["decisions"] == [[TOGGLE, True]]
