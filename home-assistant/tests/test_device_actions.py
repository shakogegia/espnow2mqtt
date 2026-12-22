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


@pytest.fixture
async def calls(hass, mqtt_mock):
    services = ["toggle", "turn_on", "turn_off"]
    recorded = {s: async_mock_service(hass, "light", s) for s in services}
    recorded["unlock"] = async_mock_service(hass, "lock", "unlock")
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


async def test_refuses_another_device(hass, calls):
    await send(hass, call(), topic="espnow2mqtt/a10203040507/call")
    assert not any(calls.values())
