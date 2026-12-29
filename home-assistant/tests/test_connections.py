"""How a device reaches the bridge, if the user chooses it."""

from homeassistant.components.mqtt.const import MQTT_CONNECTION_STATE
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.dispatcher import async_dispatcher_send
import pytest

from custom_components.espnow2mqtt.connections import connections_text, parse_connections

# pytest finds the fixtures of the other files by their names here
from test_links import BRIDGE, BUTTON, LAMP, entry, send  # noqa: F401
from test_replaced_device import NEW, describe, devices, new, ws  # noqa: F401

TOPIC = f"{BRIDGE}/connections"
CAN_CHOOSE = {"max_links": 2, "links_version": 4, "connections": True}


def published(mqtt_mock):
    calls = [c for c in mqtt_mock.async_publish.call_args_list if c.args[0] == TOPIC]
    assert all(c.args[3] is True or c.kwargs.get("retain") for c in calls)
    return [c.args[1] for c in calls]


@pytest.fixture
async def choose(hass, entry, ws):
    await send(hass, f"{BRIDGE}/health", CAN_CHOOSE)

    async def choose(mac, connection):
        answer = await ws("set_connection", mac=mac, connection=connection)
        return None if answer["success"] else answer["error"].get("translation_key")

    return choose


def test_the_list_skips_what_it_can_not_read():
    text = f"{BUTTON}={LAMP} {LAMP}=direct x=direct {BUTTON} {LAMP}=near ="
    assert parse_connections(text) == {BUTTON: LAMP, LAMP: "direct"}
    assert connections_text(parse_connections(text)) == f"{BUTTON}={LAMP} {LAMP}=direct"
    assert parse_connections("") == {}


async def test_the_bridge_gets_what_the_user_chose(entry, choose, mqtt_mock):
    assert devices(entry)[BUTTON]["connection"] is None
    assert await choose(BUTTON, LAMP) is None
    assert devices(entry)[BUTTON]["connection"] == LAMP
    assert await choose(LAMP, "direct") is None
    assert await choose(LAMP, "direct") is None  # which changes nothing
    assert await choose(BUTTON, None) is None
    assert devices(entry)[BUTTON]["connection"] is None
    assert await choose(LAMP, None) is None
    # An empty message deletes the list on the broker
    both = f"{BUTTON}={LAMP} {LAMP}=direct"
    assert published(mqtt_mock) == [f"{BUTTON}={LAMP}", both, f"{LAMP}=direct", ""]


async def test_only_what_can_work_can_be_chosen(hass, entry, choose, mqtt_mock):
    assert await choose(BUTTON, BUTTON) == "invalid_connection"
    assert await choose(BUTTON, "b20203040506") == "unknown_device"
    assert await choose("b20203040506", "direct") == "unknown_device"
    await send(hass, f"{BRIDGE}/health", {"links_version": 4})
    assert await choose(BUTTON, LAMP) == "connections_unsupported"
    await send(hass, f"{BRIDGE}/availability", "offline")
    assert await choose(BUTTON, LAMP) == "bridge_offline"
    assert published(mqtt_mock) == []


async def test_a_choice_that_was_not_sent_is_not_shown(entry, choose, mqtt_mock):
    assert await choose(BUTTON, LAMP) is None
    sent = mqtt_mock.async_publish.side_effect
    mqtt_mock.async_publish.side_effect = HomeAssistantError("no connection")
    await choose(BUTTON, "direct")
    assert devices(entry)[BUTTON]["connection"] == LAMP
    # The second try sends it
    mqtt_mock.async_publish.side_effect = sent
    assert await choose(BUTTON, "direct") is None
    assert published(mqtt_mock)[-1] == f"{BUTTON}=direct"
    assert devices(entry)[BUTTON]["connection"] == "direct"


async def test_the_broker_keeps_it(hass, entry, choose, mqtt_mock):
    gone = "b20203040506"
    await send(hass, TOPIC, f"{BUTTON}={LAMP} {gone}=direct {LAMP}={gone}")
    assert devices(entry)[BUTTON]["connection"] == LAMP
    # That relay was forgotten, so the device chooses by itself
    assert devices(entry)[LAMP]["connection"] is None
    assert await choose(LAMP, "direct") is None
    assert published(mqtt_mock) == [f"{BUTTON}={LAMP} {LAMP}=direct"]


async def test_the_bridge_says_that_a_choice_does_not_work(hass, entry, choose):
    assert await choose(BUTTON, LAMP) is None
    heard = {"rssi": -60, "loss": 0, "route": "Bridge"}
    await send(hass, f"espnow2mqtt/{LAMP}/diagnostics", {**heard, "is_relay": True, "awake": True})
    await send(hass, f"espnow2mqtt/{BUTTON}/diagnostics", {**heard, "choice_failed": True})
    found = devices(entry)
    assert (found[LAMP]["is_relay"], found[LAMP]["choice_failed"]) == (True, False)
    assert (found[BUTTON]["is_relay"], found[BUTTON]["choice_failed"]) == (False, True)
    # Another choice may work
    assert await choose(BUTTON, "direct") is None
    assert not devices(entry)[BUTTON]["choice_failed"]


async def test_a_relay_stays_one_until_it_says_otherwise(hass, entry):
    async def heard(**more):
        payload = {"rssi": -60, "loss": 0, "route": "Bridge", **more}
        await send(hass, f"espnow2mqtt/{LAMP}/diagnostics", payload)
        return devices(entry)[LAMP]["is_relay"]

    async def runs(version):
        device = {"name": "Lamp", "sw_version": f"espnow2mqtt {version}"}
        config = {"device": device, "origin": {"name": "espnow2mqtt"}, "components": {}}
        await send(hass, f"homeassistant/device/espnow2mqtt_{LAMP}/config", config)

    assert not await heard()
    assert await heard(is_relay=True)
    # A bridge that has just started doesn't know it
    assert await heard()
    # An older ESP8266 never says it, so its start says nothing
    await runs("0.48.0")
    assert await heard(start="power")
    # A newer one says it with its start, unless somebody turned that off
    await runs("0.48.1")
    assert await heard(start="software", is_relay=True)
    assert await heard()
    assert not await heard(start="software")


async def test_a_device_in_long_range_mode(hass, entry):
    topic = f"espnow2mqtt/{BUTTON}/diagnostics"
    heard = {"rssi": -95, "loss": 0, "route": "Bridge"}
    await send(hass, topic, {**heard, "long_range": True})
    assert devices(entry)[BUTTON]["long_range"]
    await send(hass, topic, heard)
    assert not devices(entry)[BUTTON]["long_range"]


async def test_the_bridge_says_why_it_cannot_show_a_device(hass, entry):
    topic = f"espnow2mqtt/{BUTTON}/diagnostics"
    heard = {"rssi": -60, "loss": 0, "route": "Bridge"}
    await send(hass, topic, {**heard, "problem": "it is too large"})
    assert devices(entry)[BUTTON]["problem"] == "it is too large"
    await send(hass, topic, {**heard, "problem": 5})
    assert devices(entry)[BUTTON]["problem"] == ""


async def test_a_new_board_gets_the_choice_and_is_the_relay(entry, choose, new, ws, mqtt_mock):
    assert await choose(BUTTON, LAMP) is None
    assert (await ws("replace_device", mac=BUTTON, by=NEW))["success"]
    assert devices(entry)[NEW]["connection"] == LAMP
    assert published(mqtt_mock)[-1] == f"{NEW}={LAMP}"


async def test_a_new_relay_takes_the_place_of_the_old_one(entry, choose, new, ws, mqtt_mock):
    assert await choose(LAMP, BUTTON) is None
    assert await choose(NEW, BUTTON) is None
    assert (await ws("replace_device", mac=BUTTON, by=NEW))["success"]
    assert devices(entry)[LAMP]["connection"] == NEW
    assert devices(entry)[NEW]["connection"] is None
    assert published(mqtt_mock)[-1] == f"{LAMP}={NEW}"


async def test_a_broker_that_lost_the_choices_gets_them_again(hass, entry, choose, mqtt_mock):
    async_dispatcher_send(hass, MQTT_CONNECTION_STATE, True)
    await hass.async_block_till_done()
    assert published(mqtt_mock) == []  # nobody chose anything
    assert await choose(BUTTON, LAMP) is None
    async_dispatcher_send(hass, MQTT_CONNECTION_STATE, False)
    async_dispatcher_send(hass, MQTT_CONNECTION_STATE, True)
    await hass.async_block_till_done()
    assert published(mqtt_mock) == [f"{BUTTON}={LAMP}"] * 2
