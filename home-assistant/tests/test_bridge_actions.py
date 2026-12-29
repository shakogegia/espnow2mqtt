"""What the page asks a bridge for over ESPHome, with a stand-in for ESPHome's integration."""

import json
from types import SimpleNamespace

from aioesphomeapi import APIConnectionError
from homeassistant.config_entries import ConfigFlow
from homeassistant.helpers import entity_registry as er
from homeassistant.util import dt as dt_util
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    async_fire_mqtt_message,
    mock_config_flow,
    mock_integration,
    mock_platform,
)

from custom_components.espnow2mqtt import bridge_actions, handover, hub as hub_module, usb_update
from custom_components.espnow2mqtt.const import DOMAIN

MAC = "b10203040506"
MAC_TEXT = "b1:02:03:04:05:06"


async def set_up(hass, entry):
    return True


@pytest.fixture
async def entry(hass, mqtt_mock, hass_storage, enable_custom_integrations, monkeypatch):
    monkeypatch.setattr(handover, "POLL", 0)
    monkeypatch.setattr(handover, "CONNECT_TIMEOUT", 0.1)
    monkeypatch.setattr(hub_module, "NOTIFY_DELAY", 0)
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    discovery = {
        "device": {"identifiers": [f"{DOMAIN}_bridge_{MAC}"], "name": "ESP-NOW Bridge"},
        "availability_topic": f"{DOMAIN}/bridge/availability",
        "components": {},
    }
    topic = f"homeassistant/device/{DOMAIN}_bridge_{MAC}/config"
    async_fire_mqtt_message(hass, topic, json.dumps(discovery))
    async_fire_mqtt_message(hass, f"{DOMAIN}/bridge/availability", "online")
    await hass.async_block_till_done()
    return entry


class Bridge:
    """A bridge in ESPHome's integration, and the pins that it got."""

    def __init__(self, mac, action="set_led"):
        self.calls = []
        self.answer = SimpleNamespace(success=True, error_message="", response_data=b"")
        self.entry = MockConfigEntry(domain="esphome", unique_id=mac)
        self.data = SimpleNamespace(
            available=True,
            device_info=SimpleNamespace(project_name="shakogegia.espnow2mqtt"),
            client=SimpleNamespace(noise_psk="key", execute_service=self.execute_service),
            services={1: SimpleNamespace(name=action)},
        )

    async def execute_service(self, action, data, *, return_response, timeout):
        self.calls.append((action.name, data))
        return self.answer

    async def add(self, hass):
        self.entry.add_to_hass(hass)
        self.entry.runtime_data = self.data
        mock_integration(hass, MockModule("esphome", async_setup_entry=set_up))
        mock_platform(hass, "esphome.config_flow", None)
        with mock_config_flow("esphome", ConfigFlow):
            assert await hass.config_entries.async_setup(self.entry.entry_id)
        await hass.async_block_till_done()
        return self


@pytest.fixture
async def ask(hass, entry, hass_ws_client):
    client = await hass_ws_client(hass)

    async def ask(pin, **values):
        await client.send_json_auto_id(
            {"type": f"{DOMAIN}/set_led", "bridge": "bridge", "pin": pin, **values}
        )
        return await client.receive_json()

    return ask


def led(entry):
    return entry.runtime_data.snapshot()["bridges"][0]["led"]


async def test_set_and_remove_the_pin(hass, entry, ask):
    other = await Bridge("b1:02:03:04:05:07").add(hass)
    assert not led(entry)["can_set"]
    bridge = await Bridge("b1:02:03:04:05:06").add(hass)
    assert led(entry) == {
        "can_set": True,
        "can_set_color": False,  # it has older firmware
        "pin": None,
        "inverted": False,
        "color": False,
    }

    assert (await ask(8, inverted=True))["success"]
    assert (await ask(None))["success"]
    assert bridge.calls == [
        ("set_led", {"pin": 8, "inverted": True}),
        ("set_led", {"pin": -1, "inverted": False}),
    ]
    assert other.calls == []


async def test_set_the_pin_of_a_color_led(hass, entry, ask):
    bridge = await Bridge("b1:02:03:04:05:06", "set_color_led").add(hass)
    assert led(entry)["can_set_color"]
    assert (await ask(48, color=True))["success"]
    assert bridge.calls == [("set_color_led", {"pin": 48})]
    # An older one can't
    bridge.data.services = {1: SimpleNamespace(name="set_led")}
    assert "can't reach the bridge" in (await ask(48, color=True))["error"]["message"]

    state = json.dumps({"led": "ON", "led_pin": 48, "led_inverted": False, "led_color": True})
    async_fire_mqtt_message(hass, f"{DOMAIN}/bridge/state", state)
    await hass.async_block_till_done()
    assert (led(entry)["pin"], led(entry)["color"]) == (48, True)


async def test_the_page_knows_the_pin(hass, entry):
    topic = f"{DOMAIN}/bridge/state"
    state = {"led": "ON", "led_pin": 8, "led_inverted": True}
    async_fire_mqtt_message(hass, topic, json.dumps(state))
    await hass.async_block_till_done()
    assert (led(entry)["pin"], led(entry)["inverted"]) == (8, True)
    async_fire_mqtt_message(hass, topic, "{}")
    await hass.async_block_till_done()
    assert (led(entry)["pin"], led(entry)["inverted"]) == (None, False)


async def test_the_bridge_says_why_it_refuses_a_pin(hass, entry, ask):
    bridge = await Bridge("b1:02:03:04:05:06").add(hass)
    reason = "The board's USB connector needs this pin"
    bridge.answer = SimpleNamespace(success=False, error_message=reason)
    assert (await ask(18))["error"]["message"] == reason


async def test_a_bridge_that_is_not_there(hass, entry, ask):
    # From its own YAML, or with older firmware
    old = await Bridge("b1:02:03:04:05:06", "set_backup_key").add(hass)
    assert not led(entry)["can_set"]
    assert "can't reach the bridge" in (await ask(8))["error"]["message"]
    assert all(name != "set_led" for name, _ in old.calls)

    old.data.services = {1: SimpleNamespace(name="set_led")}
    old.data.available = False
    assert led(entry)["can_set"]
    assert "can't reach the bridge" in (await ask(8))["error"]["message"]


@pytest.fixture
async def choose(hass, entry, hass_ws_client, monkeypatch):
    monkeypatch.setattr(bridge_actions, "ANTENNA_TEST", 0)
    client = await hass_ws_client(hass)

    async def choose(low, high):
        message = {"type": f"{DOMAIN}/set_antenna", "bridge": "bridge", "low": low, "high": high}
        await client.send_json_auto_id(message)
        return await client.receive_json()

    return choose


def antenna(entry):
    return entry.runtime_data.snapshot()["bridges"][0]["antenna"]


async def test_choose_the_antenna(hass, entry, choose):
    assert antenna(entry) == {"can_set": False, "low": [], "high": []}
    bridge = await Bridge("b1:02:03:04:05:06", "set_antenna").add(hass)
    assert antenna(entry)["can_set"]
    assert (await choose([3], [14]))["success"]
    # The second one tells the bridge to keep it
    assert bridge.calls == [("set_antenna", {"low": [3], "high": [14]})] * 2

    topic = f"{DOMAIN}/bridge/state"
    async_fire_mqtt_message(hass, topic, json.dumps({"antenna_low": [3], "antenna_high": [14]}))
    await hass.async_block_till_done()
    assert antenna(entry) == {"can_set": True, "low": [3], "high": [14]}
    async_fire_mqtt_message(hass, topic, json.dumps({"antenna_low": "3", "antenna_high": [None]}))
    await hass.async_block_till_done()
    assert antenna(entry) == {"can_set": True, "low": [], "high": []}


async def test_an_antenna_that_loses_the_bridge_is_not_kept(hass, entry, choose):
    bridge = await Bridge("b1:02:03:04:05:06", "set_antenna").add(hass)
    answer = bridge.execute_service

    async def gone_after_the_first(action, data, **options):
        if bridge.calls:
            raise TimeoutError
        return await answer(action, data, **options)

    bridge.data.client.execute_service = gone_after_the_first
    assert "goes back" in (await choose([3], [14]))["error"]["message"]
    assert len(bridge.calls) == 1


async def test_the_bridge_says_why_it_refuses_an_antenna(hass, entry, choose):
    bridge = await Bridge("b1:02:03:04:05:06", "set_antenna").add(hass)
    reason = "The board's USB connector needs this pin"
    bridge.answer = SimpleNamespace(success=False, error_message=reason)
    assert (await choose([], [18]))["error"]["message"] == reason
    assert len(bridge.calls) == 1
    bridge.answer = SimpleNamespace(success=True, error_message="")
    first = bridge.execute_service

    async def refuses_to_keep_it(action, data, **options):
        answer = await first(action, data, **options)
        bridge.answer = SimpleNamespace(success=False, error_message="The bridge can't write")
        return answer

    bridge.data.client.execute_service = refuses_to_keep_it
    assert (await choose([], [5]))["error"]["message"] == "The bridge can't write"


@pytest.mark.parametrize("pins", [[-1], [100], ["8"], [1, 2, 3, 4, 5], None])
async def test_only_pins_choose_the_antenna(hass, entry, choose, pins):
    bridge = await Bridge("b1:02:03:04:05:06", "set_antenna").add(hass)
    assert (await choose(pins, []))["error"]["code"] == "invalid_format"
    assert (await choose([], pins))["error"]["code"] == "invalid_format"
    assert bridge.calls == []


@pytest.mark.parametrize("pin", [-1, 100, "8", 1.5])
async def test_only_a_number_of_a_pin(hass, entry, ask, pin):
    bridge = await Bridge("b1:02:03:04:05:06").add(hass)
    assert (await ask(pin))["error"]["code"] == "invalid_format"
    assert bridge.calls == []


@pytest.mark.parametrize("error", [TimeoutError, APIConnectionError])
async def test_a_bridge_that_stops_answering(hass, entry, ask, error):
    async def stop(*args, **kwargs):
        raise error

    bridge = await Bridge("b1:02:03:04:05:06").add(hass)
    bridge.data.client.execute_service = stop
    assert (await ask(8))["error"]["translation_key"] == "bridge_unreachable"


async def test_nothing_works_without_the_broker(hass, entry, ask, mqtt_mock):
    bridge = await Bridge("b1:02:03:04:05:06").add(hass)
    mqtt_mock.connected = False
    assert (await ask(8))["error"]["translation_key"] == "mqtt_disconnected"
    assert bridge.calls == []


async def test_the_page_finds_the_update_of_the_bridge(hass, entry):
    def update_entity():
        return entry.runtime_data.snapshot()["bridges"][0]["update_entity"]

    entities = er.async_get(hass)
    other = await Bridge("b1:02:03:04:05:07").add(hass)
    entities.async_get_or_create("update", "esphome", "other", config_entry=other.entry)
    assert update_entity() is None
    bridge = await Bridge("b1:02:03:04:05:06").add(hass)
    # ESPHome's dashboard adds this one, and it can't install a version of this project
    entities.async_get_or_create("update", "esphome", MAC_TEXT, config_entry=bridge.entry)
    assert update_entity() is None
    own = entities.async_get_or_create(
        "update", "esphome", f"{MAC_TEXT}-update-firmware", config_entry=bridge.entry
    )
    assert update_entity() == own.entity_id
    # It was on a USB cable before, and that entity never works again
    entities.async_get_or_create("update", DOMAIN, MAC, config_entry=entry)
    assert update_entity() == own.entity_id


async def test_what_a_bridge_said_for_esphome_goes_once_it_is_there(hass, entry):
    """It could only bring back an old IP address. See test_a_board_that_became_a_device."""
    hub = entry.runtime_data
    now = dt_util.utcnow()
    assert not hub._needs_no_offer(MAC, now)  # somebody may want to add it
    await Bridge("b1:02:03:04:05:07").add(hass)
    assert not hub._needs_no_offer(MAC, now)
    assert not hub._needs_no_offer("b10203040507", now)  # none of ours
    await Bridge(MAC_TEXT).add(hass)
    assert hub._needs_no_offer(MAC, now)


# A new bridge that takes the place of a dead one


async def say(hass, topic, payload, retain=False):
    text = payload if isinstance(payload, str) else json.dumps(payload)
    async_fire_mqtt_message(hass, topic, text, retain=retain)
    await hass.async_block_till_done()


def discovery(mac, name):
    topic = f"homeassistant/device/{DOMAIN}_bridge_{mac}/config"
    return topic, {"device": {}, "availability_topic": f"{DOMAIN}/{name}/availability"}


async def test_a_new_bridge_takes_over(hass, entry, hass_ws_client, mqtt_mock):
    bridge = await Bridge("b1:02:03:04:05:06", action="set_name").add(hass)
    await say(hass, *discovery("b1020304ffff", "garage"))
    client = await hass_ws_client(hass)

    async def take_over(old):
        await client.send_json_auto_id(
            {"type": f"{DOMAIN}/take_over", "bridge": "bridge", "old": old}
        )
        return await client.receive_json()

    assert (await take_over("garage"))["error"]["translation_key"] == "unknown_bridge"
    await say(hass, f"{DOMAIN}/garage/availability", "online")
    assert (await take_over("garage"))["error"]["translation_key"] == "old_bridge_online"
    await say(hass, f"{DOMAIN}/garage/availability", "offline")
    can = {b["name"]: b["can_take_over"] for b in entry.runtime_data.snapshot()["bridges"]}
    assert can == {"bridge": True, "garage": False}
    assert (await take_over("garage"))["success"]
    assert bridge.calls == [("set_name", {"name": "garage"})]
    bridge.answer = SimpleNamespace(success=False, error_message="It has devices")
    assert (await take_over("garage"))["error"]["message"] == "It has devices"

    # It restarts with the other name, and nothing is left of the first one
    mqtt_mock.async_publish.reset_mock()
    await say(hass, f"{DOMAIN}/bridge/availability", "offline")
    await say(hass, *discovery(MAC, "garage"))
    cleared = {c.args[0] for c in mqtt_mock.async_publish.call_args_list if c.args[1] == ""}
    kept = ("state", "health", "links", "connections", "availability")
    assert cleared == {f"{DOMAIN}/bridge/{key}" for key in kept}


@pytest.mark.parametrize("in_use", ["online", "devices", "devices of an old bridge"])
async def test_a_name_that_is_in_use_stays(hass, entry, mqtt_mock, in_use):
    if in_use != "online":
        await say(hass, f"{DOMAIN}/bridge/availability", "offline")
        device = {
            "device": {"name": "Gate"},
            "components": {},
        }
        topic = f"{DOMAIN}/bridge/availability"
        if in_use == "devices":
            device["availability"] = [
                {"topic": topic},
                {"topic": f"{DOMAIN}/a1020304aaaa/reachable"},
            ]
        else:
            device["availability_topic"] = topic
        await say(hass, f"homeassistant/device/{DOMAIN}_a1020304aaaa/config", device)
    mqtt_mock.async_publish.reset_mock()
    await say(hass, *discovery(MAC, "garage"))
    assert "" not in [c.args[1] for c in mqtt_mock.async_publish.call_args_list]


# A bridge that is on the network but not on MQTT


async def test_a_bridge_gets_the_login_again(hass, entry, hass_ws_client, monkeypatch):
    bridge = await Bridge("b1:02:03:04:05:06", action="connect_mqtt").add(hass)
    login = {"host": "192.0.2.7", "port": 1883, "username": "me", "password": "new"}
    client = await hass_ws_client(hass)

    async def connect(name="bridge"):
        await client.send_json_auto_id({"type": f"{DOMAIN}/connect_bridge", "bridge": name})
        return await client.receive_json()

    await say(hass, f"{DOMAIN}/bridge/availability", "offline")
    assert (await connect("garage"))["error"]["translation_key"] == "unknown_bridge"
    # Nobody has typed a login since the version that took it from the MQTT integration
    assert (await connect())["error"]["translation_key"] == "mqtt_login_missing"
    assert bridge.calls == []
    assert not entry.runtime_data.snapshot()["has_mqtt_login"]
    hass.config_entries.async_update_entry(entry, data={"mqtt": login})
    assert entry.runtime_data.snapshot()["has_mqtt_login"]
    assert (await connect())["success"]
    assert bridge.calls == [("connect_mqtt", login)]
    bridge.answer = SimpleNamespace(success=False, error_message="The password is wrong")
    assert (await connect())["error"]["message"] == "The password is wrong"
    bridge.data.available = False
    assert (await connect())["error"]["translation_key"] == "bridge_unreachable"


# New firmware for the bridge


async def test_look_for_updates_when_the_page_opens(
    hass, entry, hass_ws_client, aioclient_mock, monkeypatch
):
    monkeypatch.setattr(bridge_actions, "LOOK_EVERY", 0)
    asked = []

    async def ask_bridge(hass, entity_id):
        asked.append(entity_id)

    async def open_page():
        """Return how often it asked the website, and the bridge."""
        asked.clear()
        aioclient_mock.mock_calls.clear()
        client = await hass_ws_client(hass)
        await client.send_json_auto_id({"type": f"{DOMAIN}/subscribe"})
        assert (await client.receive_json())["success"]
        await client.receive_json()
        await hass.async_block_till_done(wait_background_tasks=True)
        await client.close()
        return len(aioclient_mock.mock_calls), len(asked)

    def website(**answer):
        aioclient_mock.clear_requests()
        aioclient_mock.get(usb_update.WIFI_MANIFEST, **answer)

    def firmware(latest, **more):
        versions = {"installed_version": "1.2.0", "latest_version": latest, **more}
        hass.states.async_set(own.entity_id, "on" if latest != "1.2.0" else "off", versions)

    monkeypatch.setattr(bridge_actions, "async_update_entity", ask_bridge)
    website(json={"version": "1.3.0"})
    assert await open_page() == (0, 0)  # somebody built this one in ESPHome
    bridge = await Bridge(MAC_TEXT).add(hass)
    own = er.async_get(hass).async_get_or_create(
        "update", "esphome", f"{MAC_TEXT}-update-firmware", config_entry=bridge.entry
    )
    firmware("1.2.0")
    assert await open_page() == (1, 1)
    assert asked == [own.entity_id]
    firmware("1.3.0")
    assert await open_page() == (1, 0)  # the bridge knows it already
    firmware("1.2.0", in_progress=True)
    assert await open_page() == (0, 0)
    firmware("1.2.0")
    website(json={"version": "1.2.0"})
    assert await open_page() == (1, 0)

    # The next one looks again if this one couldn't
    monkeypatch.setattr(bridge_actions, "LOOK_EVERY", 600)
    for wrong in ({"status": 404}, {"text": "<html>"}, {"json": {}}):
        website(**wrong)
        assert await open_page() == (1, 0)
    website(json={"version": "1.3.0"})
    assert await open_page() == (1, 1)
    assert await open_page() == (0, 0)  # that was only a moment ago

    entry.runtime_data.bridge_actions._look_again.clear()
    async_fire_mqtt_message(hass, f"{DOMAIN}/bridge/availability", "offline")
    assert await open_page() == (0, 0)


async def test_choose_the_channel_of_a_bridge_on_a_network_cable(hass, entry, hass_ws_client):
    page = await hass_ws_client(hass)

    async def ask(kind, **values):
        await page.send_json_auto_id({"type": f"{DOMAIN}/{kind}", "bridge": "bridge", **values})
        return await page.receive_json()

    def shown():
        return entry.runtime_data.snapshot()["bridges"][0]

    assert not shown()["can_set_channel"]
    bridge = await Bridge(MAC_TEXT, "set_channel").add(hass)
    bridge.data.device_info.project_name = ""  # it has its own YAML
    bridge.data.services[2] = SimpleNamespace(name="scan_channels")
    assert shown()["can_set_channel"]
    # It hasn't said on which channel it is
    assert (await ask("suggest_channel"))["error"]["translation_key"] == "bridge_unreachable"
    async_fire_mqtt_message(hass, f"{DOMAIN}/bridge/health", json.dumps({"channel": 1}))
    await hass.async_block_till_done()

    loads = [[1, 5, 300], [6, 2, 90], [11, 3, 200]]
    bridge.answer.response_data = json.dumps({"channels": loads}).encode()
    assert (await ask("suggest_channel"))["result"] == {
        "channel": 6,
        "reason": "quietest",
        "current": 1,
        "networks": {"1": 5, "6": 2, "11": 3},
    }
    assert (await ask("set_channel", channel=6))["success"]
    assert bridge.calls[-1] == ("set_channel", {"channel": 6})

    for nonsense in (b"", b"[]", b'{"channels": 5}', b'{"channels": [[1, 2], ["a", 1, 1], 7]}'):
        bridge.answer.response_data = nonsense
        assert (await ask("suggest_channel"))["result"]["networks"] == {}
