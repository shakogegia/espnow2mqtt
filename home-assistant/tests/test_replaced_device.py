"""A new board that takes the place of a broken one."""

from homeassistant.helpers import device_registry as dr, entity_registry as er
import pytest
from pytest_homeassistant_custom_component.common import async_fire_mqtt_message

from custom_components.espnow2mqtt import hub as hub_module
from custom_components.espnow2mqtt.const import DOMAIN
from custom_components.espnow2mqtt.links import FORMAT

# pytest finds the fixtures of the other files by their names here
from test_links import (  # noqa: F401
    BUTTON,
    LAMP,
    add,
    change_links,
    entry,
    last_list,
    own,
    send,
    shown,
)

NEW = "a30203040506"
NEW_MARK = "00112233445566aa"
BUTTON_PARTS = {
    "button": {"platform": "event", "event_types": ["long press"]},
    "motion": {"platform": "binary_sensor", "device_class": "motion"},
    "humidity": {"platform": "sensor", "unit_of_measurement": "%"},
}
LIGHT = {"light": {"platform": "light", "command_topic": "x/set"}}


async def describe(hass, mac, name, components):
    config = {
        "origin": {"name": "espnow2mqtt"},
        "device": {"identifiers": [f"espnow2mqtt_{mac}"], "name": name},
        "availability_topic": "espnow2mqtt/bridge/availability",
        "components": {
            key: {
                "unique_id": f"espnow2mqtt_{mac}_{key}",
                "name": key,
                "state_topic": f"espnow2mqtt/{mac}/state/{key}",
                **component,
            }
            for key, component in components.items()
        },
    }
    await send(hass, f"homeassistant/device/espnow2mqtt_{mac}/config", config)


@pytest.fixture
async def ws(hass, hass_ws_client):
    client = await hass_ws_client(hass)

    async def ws(command, **fields):
        await client.send_json_auto_id({"type": f"{DOMAIN}/{command}", **fields})
        return await client.receive_json()

    return ws


@pytest.fixture
async def new(hass, entry, monkeypatch, mqtt_mock):
    """The same firmware on another board, and a bridge that forgets the old one when asked."""
    await describe(hass, BUTTON, "Button", {**BUTTON_PARTS, "status": {"platform": "sensor"}})
    await describe(hass, LAMP, "Lamp", LIGHT)
    await describe(hass, NEW, "Button", {**BUTTON_PARTS, "extra": {"platform": "sensor"}})
    await own(hass, NEW, NEW_MARK)
    monkeypatch.setattr(hub_module, "FORGET_TIMEOUT", 5)

    async def forget(topic, *_, **__):
        if topic.endswith("e2m_forget"):
            mac = topic.split("/")[1]
            async_fire_mqtt_message(hass, f"homeassistant/device/espnow2mqtt_{mac}/config", "")

    mqtt_mock.async_publish.side_effect = forget


def devices(entry):
    return {device["mac"]: device for device in entry.runtime_data.snapshot()["devices"]}


async def test_a_new_board_gets_what_the_old_one_had(hass, entry, new, ws):
    entities, registry = er.async_get(hass), dr.async_get(hass)
    old, now = devices(entry)[BUTTON], devices(entry)[NEW]
    entities.async_update_entity("sensor.button_humidity", name="Damp", labels={"cellar"})
    entities.async_update_entity(
        "binary_sensor.button_motion", disabled_by=er.RegistryEntryDisabler.USER
    )
    registry.async_update_device(old["device_id"], name_by_user="Cellar", area_id="cellar")
    await hass.async_block_till_done()

    answer = await ws("replacement", mac=BUTTON, by=NEW)
    assert answer["result"] == {
        "name": "Cellar",
        "kept": ["event.button_button", "sensor.button_humidity", "binary_sensor.button_motion"],
        "gone": ["status"],
        "users": [],
    }
    assert (await ws("replace_device", mac=BUTTON, by=NEW))["success"]
    await hass.async_block_till_done()

    assert BUTTON not in devices(entry)
    assert registry.async_get(old["device_id"]) is None
    ids = {e["key"]: e["entity_id"] for e in devices(entry)[NEW]["entities"]}
    assert ids == {
        "button": "event.button_button",
        "motion": "binary_sensor.button_motion",
        "humidity": "sensor.button_humidity",
        "extra": "sensor.button_extra",
    }
    damp = entities.async_get("sensor.button_humidity")
    assert (damp.name, damp.labels, damp.device_id) == ("Damp", {"cellar"}, now["device_id"])
    assert entities.async_get("binary_sensor.button_motion").disabled
    device = registry.async_get(now["device_id"])
    assert (device.name_by_user, device.area_id) == ("Cellar", "cellar")
    assert hass.states.get("sensor.button_humidity_2") is None
    assert hass.states.get("sensor.button_status") is None


async def test_the_battery_moves_to_the_new_board(entry, new, ws):
    for wrong in ({"capacity": 0, "sleep_current": 20}, {"capacity": 2000, "sleep_current": 1.5}):
        assert not (await ws("set_battery", mac=BUTTON, **wrong))["success"]
    own = {"capacity": 2000, "sleep_current": 20}
    battery = {"capacity": 2000, "sleep_current": 35, "board": "lilygo-t7-s3"}
    # An own value leaves no board behind
    for said in (battery, own, battery):
        assert (await ws("set_battery", mac=BUTTON, **said))["success"]
        assert devices(entry)[BUTTON]["battery"] == said
    assert entry.runtime_data._saved()[BUTTON]["battery"] == battery
    assert (await ws("replace_device", mac=BUTTON, by=NEW))["success"]
    assert devices(entry)[NEW]["battery"] == battery


async def test_what_it_controls_goes_on(hass, entry, new, ws, add, mqtt_mock):
    assert await add("TOGGLE") is None
    assert (await ws("replace_device", mac=BUTTON, by=NEW))["success"]
    assert (
        last_list(mqtt_mock) == f"{FORMAT}\n{NEW} {NEW_MARK} button {LAMP} light TOGGLE long press"
    )
    (link,) = shown(entry)
    assert link["works"]

    # And what is controlled
    other = "a40203040506"
    await describe(hass, other, "Lamp", LIGHT)
    assert (await ws("replace_device", mac=LAMP, by=other))["success"]
    assert (
        last_list(mqtt_mock) == f"{FORMAT}\n{NEW} {NEW_MARK} button {other} light TOGGLE long press"
    )


async def test_what_is_turned_off_goes_to_the_new_device_too(hass, entry, new, ws, change_links):
    link = {"source": BUTTON, "trigger": "button", "when": "long press", "target": LAMP}
    link = {**link, "control": "light", "command": "ON"}
    assert await change_links(add=[link], paused=True) is None
    assert (await ws("replace_device", mac=BUTTON, by=NEW))["success"]
    assert [(k["source"], k["paused"], k["works"]) for k in shown(entry)] == [(NEW, True, True)]
    # It is for the key of the new one
    assert (
        await change_links(remove=[{**link, "source": NEW}], add=[{**link, "source": NEW}]) is None
    )
    assert [(k["paused"], k["new_key"]) for k in shown(entry)] == [(False, False)]


async def test_what_the_new_device_does_already_wins(hass, entry, new, ws, change_links):
    link = {"source": BUTTON, "trigger": "button", "when": "long press", "target": LAMP}
    link = {**link, "control": "light", "command": "ON"}
    assert await change_links(add=[link], paused=True) is None
    assert await change_links(add=[{**link, "source": NEW, "command": "OFF"}]) is None
    assert (await ws("replace_device", mac=BUTTON, by=NEW))["success"]
    # One press and one light have one entry, and the bridge goes on with its own
    assert [(k["source"], k["command"], k["paused"]) for k in shown(entry)] == [(NEW, "OFF", False)]
    assert await change_links(remove=[{**link, "source": NEW, "command": "OFF"}]) is None
    assert shown(entry) == []


async def test_a_link_that_the_new_one_cannot_have_goes(hass, entry, new, ws, add, mqtt_mock):
    assert await add("TOGGLE") is None
    other = "a40203040506"
    await describe(hass, other, "Lamp", {"door": {"platform": "lock", "command_topic": "x/set"}})
    assert (await ws("replace_device", mac=LAMP, by=other))["success"]
    assert last_list(mqtt_mock) == FORMAT


async def test_a_bridge_that_does_not_know_the_old_one(
    hass, entry, new, ws, mqtt_mock, monkeypatch
):
    monkeypatch.setattr(hub_module, "FORGET_TIMEOUT", 0.01)

    async def clear(topic, payload, *_, **__):
        if topic.endswith("/config") and payload == "":
            async_fire_mqtt_message(hass, topic, "")

    mqtt_mock.async_publish.side_effect = clear
    assert (await ws("replace_device", mac=BUTTON, by=NEW))["success"]
    assert list(devices(entry)) == [LAMP, NEW]
    ids = [e["entity_id"] for e in devices(entry)[NEW]["entities"]]
    assert "sensor.button_humidity" in ids


async def test_nothing_changes_if_it_cannot_work(hass, entry, new, ws):
    async def error(mac, by):
        for command in ("replacement", "replace_device"):
            answer = await ws(command, mac=mac, by=by)
        return answer["error"]["translation_key"]

    assert await error(BUTTON, BUTTON) == "not_replaceable"
    assert await error(BUTTON, "a90203040506") == "unknown_device"
    await send(hass, "espnow2mqtt/bridge/availability", "offline")
    assert (await ws("replacement", mac=BUTTON, by=NEW))["success"]
    assert await error(BUTTON, NEW) == "bridge_offline"
    assert set(devices(entry)) == {BUTTON, LAMP, NEW}
    assert er.async_get(hass).async_get("sensor.button_humidity_2")
