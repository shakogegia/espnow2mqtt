"""Gives the backup key to bridges, with a stand-in for ESPHome's integration."""

import asyncio
import base64
import json

from homeassistant.core import callback
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
)

from custom_components.espnow2mqtt import (
    backup,
    diagnostics,
    esphome_bridge,
    hub as hub_module,
)
from custom_components.espnow2mqtt.backup import valid_key
from custom_components.espnow2mqtt.const import DOMAIN
from esphome_standin import Bridge

MAC = "b10203040506"
OLD_KEY = base64.b64encode(bytes(range(32))).decode()
ON_MQTT = (
    "homeassistant/device/espnow2mqtt_bridge_b10203040506/config",
    '{"components": {"a": {"availability_topic": "espnow2mqtt/bridge/availability"}}}',
)


@pytest.fixture(autouse=True)
def fast(monkeypatch, enable_custom_integrations):
    monkeypatch.setattr(esphome_bridge, "RETRY_AFTER", (0.01,))
    monkeypatch.setattr(backup, "CONNECT_TIMEOUT", 0.1)
    monkeypatch.setattr(hub_module, "NOTIFY_DELAY", 0)


async def add(hass, bridge):
    """Let ESPHome's integration have the bridge, with what it remembers of an earlier connection."""
    bridge.add_entry()
    if bridge.connected:
        bridge.connect()
    else:
        bridge.set_actions(*bridge.actions)
    await settle(hass)
    return bridge


async def settle(hass):
    await hass.async_block_till_done(wait_background_tasks=True)


@pytest.fixture
async def entry(hass, mqtt_mock, hass_storage):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    return entry


@pytest.fixture
async def ask(hass, entry, hass_ws_client):
    client = await hass_ws_client(hass)

    async def ask(kind, **values):
        await client.send_json_auto_id({"type": f"{DOMAIN}/{kind}", **values})
        answer = await client.receive_json()
        await settle(hass)
        return answer

    return ask


async def test_a_new_bridge_gets_a_key(hass, entry, ask):
    assert (await ask("backup_key"))["result"] == {"key": None}
    bridge = await add(hass, Bridge(hass))
    (key,) = bridge.keys
    assert valid_key(key) == key
    assert (await ask("backup_key"))["result"] == {"key": key}

    # Its replacement gets the same one, and finds the devices with it
    second = await add(hass, Bridge(hass, mac="b10203040507"))
    assert set(second.keys) == {key}


async def test_only_the_bridge_can_read_the_key(hass, entry):
    """Home Assistant shows the values of an action to every integration and automation."""
    heard = []
    hass.bus.async_listen("call_service", callback(lambda event: heard.append(event.data)))
    bridge = await add(hass, Bridge(hass))
    assert bridge.keys == [entry.data["backup_key"]]
    assert [call["service"] for call in heard] == [
        "espnow2mqtt_040506_seal_key",
        "espnow2mqtt_040506_set_backup_key_sealed",
    ]
    assert bridge.keys[0] not in json.dumps(heard)


async def test_a_bridge_that_takes_the_key_only_as_it_is(hass, entry, ask):
    """A firmware before version 0.48.0, which has the key from then."""
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    async_fire_mqtt_message(hass, *ON_MQTT)
    bridge = await add(hass, Bridge(hass, actions=("connect_mqtt", "set_backup_key")))
    assert bridge.seen == []
    assert entry.runtime_data.snapshot()["bridges"][0]["backup_error"] is None
    # It can't follow to another one
    assert (await ask("set_backup_key", key=OLD_KEY))["success"]
    assert bridge.seen == []
    assert "Update it" in entry.runtime_data.snapshot()["bridges"][0]["backup_error"]
    # After its update
    bridge.set_actions("seal_key", "set_backup_key_sealed")
    await settle(hass)
    assert bridge.keys == [OLD_KEY]
    assert entry.runtime_data.snapshot()["bridges"][0]["backup_error"] is None


async def test_the_key_stays_over_a_restart(hass, entry):
    bridge = await add(hass, Bridge(hass))
    assert await hass.config_entries.async_reload(entry.entry_id)
    await settle(hass)
    assert len(bridge.keys) == 2
    assert len(set(bridge.keys)) == 1


async def test_a_bridge_that_connects_late(hass, entry):
    bridge = await add(hass, Bridge(hass, connected=False))
    assert bridge.keys == []
    bridge.connect()
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    await settle(hass)
    assert len(bridge.keys) == 1


async def test_nothing_else_gets_a_key(hass, entry):
    """Something with a name of its own and these actions, which is no bridge on MQTT."""
    other = await add(hass, Bridge(hass, name="kitchen"))
    assert other.keys == []


async def test_an_older_key(hass, entry, ask, caplog):
    bridge = await add(hass, Bridge(hass))
    assert (await ask("set_backup_key", key=f" {OLD_KEY}\n"))["success"]
    assert bridge.keys[-1] == OLD_KEY
    assert entry.data["backup_key"] == OLD_KEY

    for wrong in ("", "secret words", OLD_KEY[:-1], base64.b64encode(b"short").decode()):
        answer = await ask("set_backup_key", key=wrong)
        assert "not a backup key" in answer["error"]["message"]
    assert entry.data["backup_key"] == OLD_KEY
    assert "secret words" not in caplog.text


async def test_a_new_key_wins_over_one_that_waits(hass, entry, ask):
    bridge = Bridge(hass, connected=False)
    entry.runtime_data.backup_key.async_set(OLD_KEY)
    adding = asyncio.create_task(add(hass, bridge))
    await asyncio.sleep(0.01)
    other = base64.b64encode(bytes(32)).decode()
    entry.runtime_data.backup_key.async_set(other)
    bridge.connected = True
    await adding
    assert bridge.keys[-1] == other


async def test_what_the_bridge_says(hass, entry):
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/state", '{"backup": "None yet"}')
    async_fire_mqtt_message(hass, *ON_MQTT)
    bridge = await add(hass, Bridge(hass, key_error="The bridge can't write to its flash"))
    data = entry.runtime_data.snapshot()
    (shown,) = data["bridges"]
    assert (shown["backup"], shown["backup_error"]) == ("None yet", bridge.key_error)

    # The key itself is only in the answer to someone who asks for it
    assert bridge.keys[0] not in str(data)
    file = await diagnostics.async_get_config_entry_diagnostics(hass, entry)
    assert bridge.keys[0] not in str(file)


async def test_a_bridge_with_its_own_yaml(hass, entry):
    """It has any name. Something else can have such actions too, so it has to be a bridge on MQTT."""
    bridge = await add(hass, Bridge(hass, name="garage-bridge", project=None))
    other = await add(hass, Bridge(hass, name="shed", project=None, mac="b10203040507"))
    assert bridge.keys == other.keys == []
    async_fire_mqtt_message(hass, *ON_MQTT)
    await settle(hass)
    assert bridge.keys == [entry.data["backup_key"]]
    assert other.keys == []


async def test_only_for_administrators(hass, entry, hass_ws_client, hass_read_only_access_token):
    client = await hass_ws_client(hass, hass_read_only_access_token)
    for message in ({"type": f"{DOMAIN}/backup_key"},
                    {"type": f"{DOMAIN}/set_backup_key", "key": OLD_KEY}):  # fmt: skip
        await client.send_json_auto_id(message)
        assert (await client.receive_json())["error"]["code"] == "unauthorized"
