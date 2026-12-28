"""Gives the backup key to bridges, with a stand-in for ESPHome's integration."""

import asyncio
import base64
from types import SimpleNamespace

import pytest
from homeassistant.config_entries import ConfigFlow
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    async_fire_mqtt_message,
    mock_config_flow,
    mock_integration,
    mock_platform,
)

from custom_components.espnow2mqtt import diagnostics, handover, hub as hub_module
from custom_components.espnow2mqtt.backup import valid_key
from custom_components.espnow2mqtt.const import DOMAIN

MAC = "b1:02:03:04:05:06"
OLD_KEY = base64.b64encode(bytes(range(32))).decode()


@pytest.fixture
def expected_lingering_timers():
    return True  # Home Assistant's MQTT client keeps a periodic timer


@pytest.fixture(autouse=True)
def fast(monkeypatch, enable_custom_integrations):
    monkeypatch.setattr(handover, "POLL", 0)
    monkeypatch.setattr(handover, "CONNECT_TIMEOUT", 0.1)
    monkeypatch.setattr(hub_module, "NOTIFY_DELAY", 0)


async def set_up(hass, entry):
    return True


class Bridge:
    """A bridge in ESPHome's integration, and the keys that it got."""

    def __init__(self, project="shakogegia.espnow2mqtt", mac=MAC):
        self.keys = []
        self.error = ""
        self.data = SimpleNamespace(
            available=True,
            device_info=SimpleNamespace(project_name=project),
            client=SimpleNamespace(noise_psk="key", execute_service=self.execute_service),
            services={1: SimpleNamespace(name="set_backup_key")},
        )
        self.entry = MockConfigEntry(domain="esphome", unique_id=mac)

    async def execute_service(self, action, data, *, return_response, timeout):
        assert action.name == "set_backup_key"
        self.keys.append(data["key"])
        return SimpleNamespace(success=not self.error, error_message=self.error)

    async def add(self, hass):
        self.entry.add_to_hass(hass)
        self.entry.runtime_data = self.data
        mock_integration(hass, MockModule("esphome", async_setup_entry=set_up))
        mock_platform(hass, "esphome.config_flow", None)
        with mock_config_flow("esphome", ConfigFlow):
            assert await hass.config_entries.async_setup(self.entry.entry_id)
        # As ESPHome's integration does for each action of the bridge
        hass.services.async_register("esphome", "bridge_set_backup_key", lambda call: None)
        await settle(hass)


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
    bridge = Bridge()
    await bridge.add(hass)
    (key,) = bridge.keys
    assert valid_key(key) == key
    assert (await ask("backup_key"))["result"] == {"key": key}

    # Its replacement gets the same one, and finds the devices with it
    second = Bridge(mac="b1:02:03:04:05:07")
    await second.add(hass)
    assert set(second.keys) == {key}


async def test_the_key_stays_over_a_restart(hass, entry):
    bridge = Bridge()
    await bridge.add(hass)
    assert await hass.config_entries.async_reload(entry.entry_id)
    await settle(hass)
    assert len(bridge.keys) == 2
    assert len(set(bridge.keys)) == 1


async def test_a_bridge_that_connects_late(hass, entry):
    bridge = Bridge()
    bridge.data.available = False
    await bridge.add(hass)
    assert bridge.keys == []
    bridge.data.available = True
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    await settle(hass)
    assert len(bridge.keys) == 1


async def test_never_without_encryption(hass, entry):
    bridge = Bridge()
    bridge.data.client.noise_psk = None
    await bridge.add(hass)
    assert bridge.keys == []


@pytest.mark.parametrize("project", ["someone.else", "", None])
async def test_nothing_else_gets_a_key(hass, entry, project):
    other = Bridge(project)
    await other.add(hass)
    assert other.keys == []
    assert not entry.runtime_data.snapshot()["has_backup_key"]


async def test_an_older_key(hass, entry, ask, caplog):
    bridge = Bridge()
    await bridge.add(hass)
    assert (await ask("set_backup_key", key=f" {OLD_KEY}\n"))["success"]
    assert bridge.keys[-1] == OLD_KEY
    assert entry.data["backup_key"] == OLD_KEY

    for wrong in ("", "secret words", OLD_KEY[:-1], base64.b64encode(b"short").decode()):
        answer = await ask("set_backup_key", key=wrong)
        assert "not a backup key" in answer["error"]["message"]
    assert entry.data["backup_key"] == OLD_KEY
    assert "secret words" not in caplog.text


async def test_a_new_key_wins_over_one_that_waits(hass, entry, ask):
    bridge = Bridge()
    bridge.data.available = False
    entry.runtime_data.backup_key.async_set(OLD_KEY)
    adding = asyncio.create_task(bridge.add(hass))
    await asyncio.sleep(0.01)
    other = base64.b64encode(bytes(32)).decode()
    entry.runtime_data.backup_key.async_set(other)
    bridge.data.available = True
    await adding
    assert bridge.keys[-1] == other


async def test_what_the_bridge_says(hass, entry):
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/state", '{"backup": "None yet"}')
    async_fire_mqtt_message(
        hass,
        "homeassistant/device/espnow2mqtt_bridge_b10203040506/config",
        '{"components": {"a": {"availability_topic": "espnow2mqtt/bridge/availability"}}}',
    )
    bridge = Bridge()
    bridge.error = "The bridge can't write to its flash"
    await bridge.add(hass)
    data = entry.runtime_data.snapshot()
    (shown,) = data["bridges"]
    assert (shown["backup"], shown["backup_error"]) == ("None yet", bridge.error)

    # The key itself is only in the answer to someone who asks for it
    assert bridge.keys[0] not in str(data)
    file = await diagnostics.async_get_config_entry_diagnostics(hass, entry)
    assert bridge.keys[0] not in str(file)


async def test_a_bridge_with_its_own_yaml(hass, entry):
    """Another project can have an action with that name, so it has to be a bridge on MQTT."""
    bridge, other = Bridge(project=""), Bridge(project="", mac="b1:02:03:04:05:07")
    await bridge.add(hass)
    await other.add(hass)
    assert bridge.keys == other.keys == []
    async_fire_mqtt_message(
        hass,
        "homeassistant/device/espnow2mqtt_bridge_b10203040506/config",
        '{"components": {"a": {"availability_topic": "espnow2mqtt/bridge/availability"}}}',
    )
    await settle(hass)
    assert bridge.keys == [entry.data["backup_key"]]
    assert other.keys == []


async def test_only_for_administrators(hass, entry, hass_ws_client, hass_read_only_access_token):
    client = await hass_ws_client(hass, hass_read_only_access_token)
    for message in ({"type": f"{DOMAIN}/backup_key"},
                    {"type": f"{DOMAIN}/set_backup_key", "key": OLD_KEY}):  # fmt: skip
        await client.send_json_auto_id(message)
        assert (await client.receive_json())["error"]["code"] == "unauthorized"
