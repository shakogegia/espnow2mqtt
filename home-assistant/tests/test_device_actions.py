"""Runs the device_actions blueprint in Home Assistant's automation engine."""

import json
import shutil
from pathlib import Path

import pytest
from homeassistant.setup import async_setup_component
from pytest_homeassistant_custom_component.common import (
    async_fire_mqtt_message,
    async_mock_service,
)

BLUEPRINTS = Path(__file__).parents[1] / "blueprints"
MAC = "a10203040506"
TOPIC = f"espnow2mqtt/{MAC}/call"


@pytest.fixture
def hass_config_dir(tmp_path):
    shutil.copytree(BLUEPRINTS, tmp_path / "blueprints")
    return str(tmp_path)


@pytest.fixture
def expected_lingering_timers():
    return True  # Home Assistant's MQTT client keeps a periodic timer


WITHOUT_ENTITY = {"allowed_actions_without_entity": ["script.good_night", "notify.phone"]}


@pytest.fixture(params=[WITHOUT_ENTITY], ids=[""])
async def calls(hass, mqtt_mock, request):
    services = ["toggle", "turn_on", "turn_off"]
    recorded = {s: async_mock_service(hass, "light", s) for s in services}
    recorded["unlock"] = async_mock_service(hass, "lock", "unlock")
    for domain, service in (("script", "good_night"), ("script", "leave"), ("notify", "phone")):
        recorded[service] = async_mock_service(hass, domain, service)
    assert await async_setup_component(
        hass,
        "automation",
        {
            "automation": {
                "use_blueprint": {
                    "path": "espnow2mqtt/device_actions.yaml",
                    "input": {
                        "device_mac": MAC,
                        "allowed_actions": ["light.toggle", "light.turn_on"],
                        "allowed_entities": ["light.desk", "light.shelf"],
                        **request.param,
                    },
                }
            }
        },
    )
    await hass.async_block_till_done()
    assert hass.states.get("automation.automation_0").state == "on"
    return recorded


async def send(hass, payload, topic=TOPIC):
    text = payload if isinstance(payload, str) else json.dumps(payload)
    async_fire_mqtt_message(hass, topic, text)
    await hass.async_block_till_done()


def call(action="light.turn_on", entity="light.desk", data=""):
    return {"action": action, "entity_id": entity, "data": data}


async def test_runs_allowed_action_with_data(hass, calls):
    await send(hass, call(data='{"brightness_pct": 60, "effect": "{{ 1 + 1 }}"}'))
    (service,) = calls["turn_on"]
    assert service.data == {
        "entity_id": ["light.desk"],
        "brightness_pct": 60,
        "effect": "{{ 1 + 1 }}",  # a device can't get a template evaluated
    }


async def test_runs_allowed_action_without_data(hass, calls):
    await send(hass, call(action="light.toggle", entity="light.shelf"))
    assert calls["toggle"][0].data == {"entity_id": ["light.shelf"]}


@pytest.mark.parametrize(
    "payload",
    [
        call(action="light.turn_off"),
        call(action="lock.unlock", entity="light.desk"),
        call(action="light"),
        call(action=""),
        call(entity="light.kitchen"),
        call(entity=""),
        call(entity="all"),
        call(entity="light.desk, light.kitchen"),
        call(entity=["light.desk", "light.kitchen"]),
        call(data='{"entity_id": "light.kitchen"}'),
        call(data='{"area_id": "kitchen"}'),
        call(data='{"device_id": "x"}'),
        call(data='{"label_id": "x"}'),
        call(data='{"floor_id": "x"}'),
        call(data='{"target": {"entity_id": "light.kitchen"}}'),
        call(data="[1]"),
        call(data='"text"'),
        call(data="not json"),
        call(action="{{ 'light.turn_on' }}"),
        {},
        [],
        "not json",
        "",
    ],
)
async def test_refuses(hass, calls, payload):
    await send(hass, payload)
    assert not any(calls.values())


async def test_runs_an_action_without_an_entity(hass, calls):
    await send(hass, call(action="script.good_night", entity=""))
    await send(hass, {"action": "script.good_night"})
    assert [service.data for service in calls["good_night"]] == [{}, {}]
    text = 'The "entity_id": is {{ 1 + 1 }}'
    data = {"message": text, "data": {"tag": "door", "actions": [{"action": "OPEN"}]}}
    await send(hass, call(action="notify.phone", entity="", data=json.dumps(data)))
    assert calls["phone"][0].data == data


@pytest.mark.parametrize(
    "payload",
    [
        call(action="script.leave", entity=""),
        call(action="script.good_night"),  # on an entity that is only allowed for others
        call(action="script.good_night", entity="lock.front"),
        call(action="light.turn_on", entity=""),
        call(action="script.good_night", entity="", data='{"entity_id": "lock.front"}'),
        call(action="script.good_night", entity="", data='{"\\u0065ntity_id": "lock.front"}'),
        call(action="script.good_night", entity="", data='{"door_entity_ids": ["lock.front"]}'),
        call(action="script.good_night", entity="", data='{"entities": {"lock.front": "unlocked"}}'),
        call(action="script.good_night", entity="", data='{"add_entities": ["lock.front"]}'),
        call(action="script.good_night", entity="", data='{"a": [{"door_targets": ["lock.front"]}]}'),
        call(action="script.good_night", entity="", data='{"a": [{"target": {"area_id": "hall"}}]}'),
        call(action="notify.phone", entity="", data='{"message": "hi", "target": "someone"}'),
        call(action="script.good_night", entity="", data="[]"),
    ],
)
async def test_refuses_without_an_entity(hass, calls, payload):
    await send(hass, payload)
    assert not any(calls.values())


@pytest.mark.parametrize("calls", [{}], indirect=True, ids=["default"])
async def test_an_automation_from_before_allows_nothing_new(hass, calls):
    await send(hass, call(action="script.good_night", entity=""))
    await send(hass, call(action="light.turn_on", entity=""))
    assert not any(calls.values())
    await send(hass, call())
    assert len(calls["turn_on"]) == 1


async def test_refuses_another_device(hass, calls):
    await send(hass, call(), topic="espnow2mqtt/a10203040507/call")
    assert not any(calls.values())
