"""Runs the integration behind the ESP-NOW page in Home Assistant, on the bridge's messages."""

from datetime import timedelta
import json
import os
from pathlib import Path
import subprocess

from homeassistant.components.mqtt.const import MQTT_CONNECTION_STATE
from homeassistant.config_entries import (
    SOURCE_MQTT,
    SOURCE_USER,
    ConfigEntryState,
    ConfigFlow,
)
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.helpers import device_registry as dr, issue_registry as ir
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.helpers.json import json_bytes
from homeassistant.helpers.service_info.mqtt import MqttServiceInfo
from homeassistant.util import dt as dt_util
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    async_fire_mqtt_message,
    async_fire_time_changed,
    mock_config_flow,
    mock_integration,
    mock_platform,
)

from custom_components.espnow2mqtt import diagnostics, hub as hub_module
from custom_components.espnow2mqtt.const import DOMAIN, PERMIT_JOIN_SECONDS
from custom_components.espnow2mqtt.direct_control import stored_paused_links

MAC = "a10203040506"
BASE = f"espnow2mqtt/{MAC}"
BRIDGE = "espnow2mqtt/bridge"
CONFIG = f"homeassistant/device/espnow2mqtt_{MAC}/config"
TRANSLATIONS = Path(hub_module.__file__).parent / "translations/en.json"


@pytest.fixture(autouse=True)
def fast(monkeypatch, enable_custom_integrations):
    monkeypatch.setattr(hub_module, "NOTIFY_DELAY", 0)
    monkeypatch.setattr(hub_module, "FORGET_TIMEOUT", 0.05)


@pytest.fixture(scope="session")
def messages():
    out = subprocess.run(
        [os.environ["DUMP_MESSAGES"]], check=True, capture_output=True, text=True
    ).stdout
    found = {}
    for line in out.splitlines():
        name, topic, payload = line.split("\t")
        found.setdefault(name, []).append((topic, payload))
    return found


@pytest.fixture
async def send(hass, messages):
    async def send(name=None, topic=None, payload="", retain=False):
        for a_topic, a_payload in messages[name] if name else [(topic, payload)]:
            text = a_payload if isinstance(a_payload, str) else json.dumps(a_payload)
            async_fire_mqtt_message(hass, a_topic, text, retain=retain)
            await hass.async_block_till_done()

    return send


@pytest.fixture
async def entry(hass, mqtt_mock, hass_storage):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN, title="ESP-NOW")
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    return entry


@pytest.fixture
async def ready(entry, send):
    """An online bridge with one device, as after a restart of Home Assistant."""
    await send("bridge", retain=True)
    await send(topic=f"{BRIDGE}/availability", payload="online", retain=True)
    await send("device", retain=True)


def state(permit_join, result="none", device="", error=""):
    return {
        "permit_join": permit_join,
        "pairing_code": "",
        "pairing_result": result,
        "pairing_device": device,
        "pairing_error": error,
    }


def bridge(entry):
    (only,) = entry.runtime_data.snapshot()["bridges"]
    return only


def device(entry):
    (only,) = entry.runtime_data.snapshot()["devices"]
    return only


def published(mqtt_mock):
    return [call.args[:2] for call in mqtt_mock.async_publish.call_args_list]


# Setup


async def test_a_bridge_on_mqtt_offers_the_integration(hass, mqtt_mock):
    def found(payload):
        return hass.config_entries.flow.async_init(
            DOMAIN,
            context={"source": SOURCE_MQTT},
            data=MqttServiceInfo(
                topic=f"{BRIDGE}/availability",
                payload=payload,
                qos=0,
                retain=True,
                subscribed_topic="espnow2mqtt/+/availability",
                timestamp=0,
            ),
        )

    assert (await found("offline"))["reason"] == "no_bridge"
    form = await found("online")
    assert (form["type"], form["step_id"]) == (FlowResultType.FORM, "confirm")
    done = await hass.config_entries.flow.async_configure(form["flow_id"], {})
    assert done["type"] is FlowResultType.CREATE_ENTRY
    await hass.async_block_till_done()
    assert DOMAIN in hass.data["frontend_panels"]
    assert (await found("online"))["type"] is FlowResultType.ABORT


async def test_adding_it_by_hand_needs_mqtt(hass):
    flow = await hass.config_entries.flow.async_init(DOMAIN, context={"source": SOURCE_USER})
    assert flow["reason"] == "mqtt_missing"
    assert flow["description_placeholders"]["guide"].endswith("/start#mqtt")


async def test_adding_it_by_hand(hass, mqtt_mock):
    flow = await hass.config_entries.flow.async_init(DOMAIN, context={"source": SOURCE_USER})
    done = await hass.config_entries.flow.async_configure(flow["flow_id"], {})
    assert done["type"] is FlowResultType.CREATE_ENTRY

    # The next time, it says how to add another bridge
    flow = await hass.config_entries.flow.async_init(DOMAIN, context={"source": SOURCE_USER})
    assert (flow["type"], flow["reason"]) == (FlowResultType.ABORT, "add_wifi_bridge")
    assert flow["description_placeholders"]["guide"].endswith("/flash")


async def test_the_page_goes_and_comes_with_the_entry(hass, entry):
    assert await hass.config_entries.async_unload(entry.entry_id)
    assert DOMAIN not in hass.data["frontend_panels"]
    assert await hass.config_entries.async_setup(entry.entry_id)
    assert entry.state is ConfigEntryState.LOADED
    assert DOMAIN in hass.data["frontend_panels"]


async def test_the_devices_of_mqtt_stay_as_mqtt_made_them(hass, entry, ready, send):
    registry = dr.async_get(hass)

    def devices():
        return {next(iter(d.identifiers))[1]: d.dict_repr for d in registry.devices}

    before = devices()
    assert set(before) == {f"espnow2mqtt_{MAC}", "espnow2mqtt_bridge_b10203040506"}
    assert {device["configuration_url"] for device in before.values()} == {None}
    await send("changed", retain=True)
    assert await hass.config_entries.async_reload(entry.entry_id)
    await hass.async_block_till_done()
    assert {key: d["configuration_url"] for key, d in devices().items()} == dict.fromkeys(before)


async def test_nothing_stays_after_it_is_removed(hass, entry, ready, send, hass_storage):
    await send("diagnostics")
    await entry.runtime_data.async_decide(MAC, ("action", "light.toggle", "light.desk"), True)
    await entry.runtime_data.async_save()
    # Direct control that is turned off is only here
    await stored_paused_links(hass).async_save({"bridge": "e2m-links-1\n"})
    assert any(key.startswith(DOMAIN) for key in hass_storage)
    await hass.config_entries.async_remove(entry.entry_id)
    await hass.async_block_till_done()
    assert not any(key.startswith(DOMAIN) for key in hass_storage)


async def test_home_assistant_serves_the_page(hass, entry, hass_client):
    config = hass.data["frontend_panels"][DOMAIN].config["_panel_custom"]
    response = await (await hass_client()).get(config["module_url"])
    assert response.status == 200
    assert config["name"] in await response.text()


# What the bridge says


async def test_the_page_shows_the_bridge_and_its_device(entry, ready, send):
    assert (bridge(entry)["name"], bridge(entry)["online"]) == ("bridge", True)
    assert bridge(entry)["mac"] == "b10203040506"
    shown = device(entry)
    assert (shown["mac"], shown["name"], shown["bridge"]) == (MAC, "Test", "bridge")
    assert shown["expire_after"] == 60
    entities = {e["name"]: e["entity_id"] for e in shown["entities"]}
    assert entities["temp"] == "sensor.test_temp"
    assert len(entities) == 8  # without Forget and the diagnostics
    await send(topic=f"{BRIDGE}/health", payload={"uptime": 5, "backup": "secret"})
    assert bridge(entry)["health"] == {"uptime": 5}


async def test_an_entity_with_the_name_of_its_device(entry, ready, send):
    await described(send, main={"platform": "switch", "name": None})
    assert [e["name"] for e in device(entry)["entities"]] == ["Test"]


async def test_a_wrong_message_does_not_break_the_page(entry, ready, send, messages):
    [payload] = [p for topic, p in messages["device"] if topic == CONFIG]
    for wrong in ("60", {"seconds": 60}, True, None, 0, -5):
        config = json.loads(payload)
        for component in config["components"].values():
            component["expire_after"] = wrong
        await send(topic=CONFIG, payload=config)
        assert device(entry)["expire_after"] is None


async def test_a_bridge_gets_the_time_every_minute(entry, ready, send, mqtt_mock, freezer):
    freezer.move_to("2026-12-25T07:30:00.6Z")
    mqtt_mock.async_publish.reset_mock()
    await send(topic=f"{BRIDGE}/health", payload={"uptime": 5}, retain=True)
    assert published(mqtt_mock) == []  # it can be from a bridge that is gone
    await send(topic=f"{BRIDGE}/health", payload={"uptime": 65})
    assert published(mqtt_mock) == [(f"{BRIDGE}/set/time", "1798183801")]


async def test_only_what_a_device_sends_now_counts_as_seen(entry, ready, send):
    await send(topic=f"{BASE}/state/level", payload="5", retain=True)
    await send(topic=f"{BASE}/state/level", payload="")
    await send(topic=f"{BASE}/set/level", payload="7")
    assert device(entry)["last_seen"] is None
    await send("diagnostics")
    assert device(entry)["last_seen"]
    assert (device(entry)["rssi"], device(entry)["loss"]) == (-61, 3)
    assert device(entry)["route"] == 'Hall "plug"'
    assert device(entry)["relay"] is None  # nobody knows that device
    await send("diagnostics_early")
    assert (device(entry)["rssi"], device(entry)["loss"]) == (-61, None)


async def test_last_seen_survives_a_restart(hass, entry, ready, send):
    await send("diagnostics")
    seen = device(entry)
    assert await hass.config_entries.async_reload(entry.entry_id)
    await send("device", retain=True)
    assert device(entry)["last_seen"] == seen["last_seen"]
    assert device(entry)["rssi"] == -61


async def test_the_page_knows_the_version_of_the_integration(hass, entry, ready):
    manifest = Path(__file__).parents[2] / "custom_components/espnow2mqtt/manifest.json"
    assert entry.runtime_data.snapshot()["version"] == json.loads(manifest.read_text())["version"]


async def test_since_when_a_bridge_is_offline(hass, entry, ready, send, freezer):
    async def available(payload, *, retain=False):
        await send(topic=f"{BRIDGE}/availability", payload=payload, retain=retain)

    assert bridge(entry)["offline_since"] is None
    freezer.move_to("2026-12-25T08:00:00Z")
    await available("offline")
    gone = bridge(entry)["offline_since"]
    assert gone == "2026-12-25T08:00:00+00:00"
    freezer.move_to("2026-12-25T09:00:00Z")
    assert await hass.config_entries.async_reload(entry.entry_id)
    await available("offline", retain=True)
    assert bridge(entry)["offline_since"] == gone
    await available("online")
    assert bridge(entry)["offline_since"] is None
    # It goes while Home Assistant is off
    assert await hass.config_entries.async_reload(entry.entry_id)
    await available("offline", retain=True)
    assert bridge(entry)["offline_since"] is None


async def test_a_broker_that_restarts_is_not_the_fault_of_the_bridge(
    hass, entry, ready, send, mqtt_mock, freezer
):
    async def connected(is_connected):
        mqtt_mock.connected = is_connected
        async_dispatcher_send(hass, MQTT_CONNECTION_STATE, is_connected)
        await hass.async_block_till_done()

    # It says that the bridge is gone, and then its connection ends
    freezer.move_to("2026-12-25T08:00:00Z")
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    assert activity(entry) == ["offline"]
    await connected(False)
    assert activity(entry) == ["broker_gone"]
    await connected(False)
    assert activity(entry) == ["broker_gone"]
    freezer.move_to("2026-12-25T10:00:00Z")
    await connected(True)
    assert activity(entry) == ["broker_gone", "broker_back"]
    # The bridge gets the same time to come back as after its own restart
    assert not bridge(entry)["online"]
    assert bridge(entry)["offline_since"] is None
    assert bridge(entry)["since"] == "2026-12-25T10:00:00+00:00"
    await send(topic=f"{BRIDGE}/availability", payload="online")
    assert bridge(entry)["online"]
    assert activity(entry) == ["broker_gone", "broker_back"]

    # A bridge that was off before is its own problem
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    freezer.move_to("2026-12-25T10:01:00Z")
    await connected(False)
    await connected(True)
    assert activity(entry)[2:] == ["offline", "broker_gone", "broker_back"]
    await send(topic=f"{BRIDGE}/availability", payload="online")
    assert activity(entry)[-1] == "online"

    # If only Home Assistant loses the broker, nobody knows how the bridge is
    await connected(False)
    assert not bridge(entry)["online"]
    await connected(True)
    assert bridge(entry)["online"]


async def test_the_devices_come_back_after_a_replacement(hass, entry, ready, send):
    second = "a10203040507"

    def log():
        return [a["type"] for a in entry.runtime_data.snapshot()["activity"]]

    async def backup(state, result="none", *, retain=False):
        payload = {"backup_state": state, "pairing_result": result}
        await send(topic=f"{BRIDGE}/state", payload=payload, retain=retain)

    config = {
        "device": {"name": "Second"},
        "availability_topic": f"{BRIDGE}/availability",
        "components": {"level": {"platform": "sensor", "unique_id": "second_level"}},
    }
    await send(
        topic=f"homeassistant/device/espnow2mqtt_{second}/config", payload=config, retain=True
    )
    await send("diagnostics")
    await backup("on", retain=True)
    assert bridge(entry)["restore"] is None

    # A new bridge says "none" until it has a device from a pairing or from the backup
    await backup("none")
    await backup("on", "paired")
    assert bridge(entry)["restore"] is None
    await backup("none")
    await backup("on")
    assert sorted(bridge(entry)["restore"]["missing"]) == [MAC, second]
    await send("diagnostics")
    assert bridge(entry)["restore"]["missing"] == [second]
    assert await hass.config_entries.async_reload(entry.entry_id)
    await send("device", retain=True)
    await send(
        topic=f"homeassistant/device/espnow2mqtt_{second}/config", payload=config, retain=True
    )
    await backup("on", retain=True)
    assert bridge(entry)["restore"]["missing"] == [second]
    assert "all_back" not in log()
    await send(topic=f"espnow2mqtt/{second}/state/level", payload="5")
    assert bridge(entry)["restore"]["missing"] == []
    assert bridge(entry)["restore"]["done_at"]
    assert log()[-2:] == ["restored", "all_back"]
    await send("diagnostics")
    assert log().count("all_back") == 1


async def test_going_back_from_a_newer_version(hass, entry, ready, send, hass_storage):
    await send("diagnostics")
    await entry.runtime_data.async_save()
    assert await hass.config_entries.async_unload(entry.entry_id)
    hass_storage[DOMAIN]["data"][MAC]["from_the_future"] = 1
    assert await hass.config_entries.async_setup(entry.entry_id)
    await send("device", retain=True)
    assert device(entry)["rssi"] == -61


async def test_activity(entry, ready, send):
    await send(topic=f"{BASE}/event/button", payload={"event_type": "hold"})
    await send(
        topic=f"{BASE}/call",
        payload={"action": "light.toggle", "entity_id": "light.desk", "data": ""},
    )
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    log = entry.runtime_data.snapshot()["activity"]
    assert [a["type"] for a in log] == ["event", "call", "offline"]
    assert (log[0]["name"], log[0]["detail"], log[0]["message"]) == ("Test", "button", "hold")


@pytest.mark.parametrize(
    ("topic", "payload"),
    [
        (CONFIG, "not json"),
        (CONFIG, "[]"),
        (CONFIG, '{"device": 1, "components": {"a": 1}}'),
        (CONFIG, '{"device": {"name": 5}, "components": {"a": 1, "b": {"unique_id": []}}}'),
        (f"{BRIDGE}/state", "not json"),
        (f"{BRIDGE}/health", '{"uptime": [], "version": null}'),
        (f"{BASE}/diagnostics", '{"rssi": "x", "loss": true}'),
        (f"{BASE}/event/nothing", "[]"),
        (f"{BASE}/call", "1"),
        ("espnow2mqtt/x", "1"),
        ("espnow2mqtt/x/y/z", "1"),
        ("homeassistant/device/other/config", "{}"),
    ],
)
async def test_broken_messages_break_nothing(entry, ready, send, topic, payload):
    await send(topic=topic, payload=payload)
    json.dumps(entry.runtime_data.snapshot())
    await send("device")
    assert device(entry)["name"] == "Test"


def activity(entry):
    return [a["type"] for a in entry.runtime_data.snapshot()["activity"]]


async def test_activity_survives_a_restart(hass, entry, ready, send):
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    await send(topic=f"{BASE}/event/button", payload={"event_type": "hold"})
    before = entry.runtime_data.snapshot()["activity"]
    assert await hass.config_entries.async_reload(entry.entry_id)
    assert entry.runtime_data.snapshot()["activity"] == before


async def test_what_an_infrared_receiver_hears_is_no_activity(entry, ready, send):
    await described(
        send, eye={"platform": "infrared", "schema": "receiver", "state_topic": f"{BASE}/event/eye"}
    )
    await send(topic=f"{BASE}/event/eye", payload={"timings": [9000, -4500, 560]})
    snapshot = entry.runtime_data.snapshot()
    assert snapshot["activity"] == []
    assert snapshot["devices"][0]["last_seen"]


async def test_a_tag_shows_in_the_activity_without_its_id(entry, ready, send):
    await described(send, reader={"platform": "tag", "topic": f"{BASE}/event/reader"})
    await send(topic=f"{BASE}/event/reader", payload={"tag": "04-A2-B3"})
    snapshot = entry.runtime_data.snapshot()
    assert [(a["type"], a["detail"]) for a in snapshot["activity"]] == [("tag", "Reader")]
    assert "04-A2-B3" not in str(snapshot)


async def test_a_busy_button_leaves_the_rest_of_the_activity(entry, ready, send):
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    for _ in range(hub_module.MAX_ACTIVITY + 5):
        await send(topic=f"{BASE}/event/button", payload={"event_type": "hold"})
    assert activity(entry) == ["offline"] + ["event"] * hub_module.MAX_ACTIVITY


def changes(entry):
    return [
        (a["type"], a["detail"], a["message"], a.get("times"))
        for a in entry.runtime_data.snapshot()["activity"]
    ]


async def described(send, **components):
    """Send the description of the device, with these components."""
    base = {"availability_topic": f"{BRIDGE}/availability"}
    parts = {
        key: {**base, "unique_id": key, "name": key.title(), **component}
        for key, component in components.items()
    }
    await send(topic=CONFIG, payload={"device": {"name": "Test"}, "components": parts})


@pytest.mark.parametrize(
    ("component", "payloads", "expected"),
    [
        ({"platform": "switch"}, ["OFF", "OFF", "ON", "ON"], ["on"]),
        (
            {"platform": "binary_sensor", "device_class": "door"},
            ["OFF", "ON", "OFF"],
            ["on", "off"],
        ),
        ({"platform": "binary_sensor", "device_class": "motion"}, ["OFF", "ON", "OFF"], ["on"]),
        (
            {"platform": "light"},
            ['{"state":"OFF"}', '{"state":"ON","brightness":9}', '{"state":"ON","brightness":99}'],
            ["on"],
        ),
        (
            {"platform": "cover"},
            ['{"state":"closed"}', '{"state":"opening"}', "{}", '{"state":"open"}'],
            ["open"],
        ),
        ({"platform": "lock"}, ['{"state":"LOCKED"}', '{"state":"UNLOCKED"}'], ["unlocked"]),
        ({"platform": "siren"}, ['{"state":"OFF"}', '{"state":"ON","volume":4}'], ["on"]),
        ({"platform": "humidifier"}, ['{"state":"OFF"}', '{"state":"ON","humidity":50}'], ["on"]),
        ({"platform": "water_heater"}, ['{"mode":"off"}', '{"mode":"eco"}'], ["eco"]),
        ({"platform": "climate"}, ['{"mode":"off"}', '{"mode":"heat"}'], ["heat"]),
        ({"platform": "number"}, ["1", "None", "1", "2.5"], ["2.5"]),
        ({"platform": "time"}, ["07:30:00", "None", "06:45:00"], ["06:45:00"]),
        (
            {"platform": "alarm_control_panel"},
            ["disarmed", "arming", "armed_away", "pending", "triggered", "None", "disarmed"],
            ["armed_away", "triggered", "disarmed"],
        ),
        (
            {"platform": "vacuum"},
            [
                '{"state":"docked"}',
                '{"state":"cleaning"}',
                '{"state":"cleaning","fan_speed":"Turbo"}',
                '{"state":"returning"}',
                '{"state":null}',
                '{"state":"docked"}',
            ],
            ["cleaning", "docked"],
        ),
        ({"platform": "lawn_mower"}, ['{"state":"mowing"}', "{}", '{"state":"error"}'], ["error"]),
        ({"platform": "device_tracker"}, ["home", "home", "not_home"], ["not_home"]),
        # In the time zone of the tests, which is that of San Diego
        (
            {"platform": "datetime"},
            ["2026-12-25T07:30:00Z", "2026-12-26T07:30:00Z"],
            ["2026-12-25 23:30:00"],
        ),
        ({"platform": "sensor"}, ["1", "2"], []),
    ],
)
async def test_activity_has_what_changes(entry, ready, send, component, payloads, expected):
    await described(send, part=component)
    for payload in payloads:
        await send(topic=f"{BASE}/state/part", payload=payload)
    kind = "sensor" if component["platform"] in ("binary_sensor", "device_tracker") else "control"
    assert changes(entry) == [(kind, "Part", state, None) for state in expected]


async def test_a_change_counts_from_what_the_broker_kept(entry, send):
    await send(topic=f"{BASE}/state/led", payload="OFF", retain=True)
    await described(send, led={"platform": "switch"})
    assert changes(entry) == []
    await send(topic=f"{BASE}/state/led", payload="ON")
    assert changes(entry) == [("control", "Led", "on", None)]


async def test_a_busy_sensor_counts_on_in_one_line(hass, entry, ready, send, freezer):
    door = {"platform": "binary_sensor", "device_class": "door"}
    await described(send, door=door, led={"platform": "switch"})

    async def change(key, times):
        for number in range(times + 1):
            freezer.tick(1)
            await send(topic=f"{BASE}/state/{key}", payload="ON" if number % 2 else "OFF")

    await change("led", 1)
    await change("door", 9)
    lines = [("sensor", "Door", "on", None), ("sensor", "Door", "off", None)]
    assert changes(entry) == [("control", "Led", "on", None), *lines, ("sensor", "Door", "on", 7)]

    freezer.tick(hub_module.CHANGE_WHILE)
    await send(topic=f"{BASE}/state/door", payload="OFF")
    assert changes(entry)[-2:] == [("sensor", "Door", "on", 7), ("sensor", "Door", "off", None)]


# Problems


@pytest.fixture
def later(hass, freezer):
    async def later(**time):
        freezer.tick(timedelta(**time))
        async_fire_time_changed(hass)
        await hass.async_block_till_done()

    return later


def config(name, bridge="bridge", **component):
    component = {"platform": "sensor", "unique_id": f"{name}_value", **component}
    return json.dumps(
        {
            "device": {"name": name, "identifiers": [name]},
            "availability_topic": f"espnow2mqtt/{bridge}/availability",
            "components": {"value": component},
        }
    )


async def test_a_packet_loss_that_lasts(hass, entry, ready, send, later):
    async def lossy(loss):
        await send(topic=f"{BASE}/diagnostics", payload={"rssi": -85, "loss": loss})
        return device(entry)["lossy"]

    assert not await lossy(45)
    await later(minutes=20)
    assert not await lossy(45)
    await later(minutes=20)
    assert await lossy(45)
    assert await hass.config_entries.async_reload(entry.entry_id)
    await send("device", retain=True)
    assert await lossy(30)
    assert not await lossy(29)
    await later(minutes=40)
    assert not await lossy(45)  # it starts again
    await later(minutes=40)
    assert not await lossy(None)  # the bridge has restarted
    assert not await lossy(45)


async def test_a_quiet_device(entry, ready, send, later):
    await later(seconds=90)
    assert not device(entry)["quiet"]  # it has never reported
    await send("diagnostics")
    await later(seconds=50)
    assert not device(entry)["quiet"]
    await later(seconds=20)
    assert device(entry)["quiet"]
    await later(seconds=60)
    assert activity(entry) == ["quiet"]

    await send("diagnostics")
    assert not device(entry)["quiet"]
    assert activity(entry) == ["quiet", "back"]
    assert entry.runtime_data.snapshot()["activity"][-1]["seconds"] == 130


async def test_a_device_that_left_is_not_missing(entry, ready, send, later):
    await described(send, keys={"platform": "device_tracker", "state_topic": f"{BASE}/state/keys"})
    await send("diagnostics")
    seen = device(entry)["last_seen"]
    await later(minutes=10)
    await send(topic=f"{BASE}/state/keys", payload="not_home")
    assert device(entry)["last_seen"] == seen  # the bridge said it, not the device
    await later(days=30)
    assert not device(entry)["quiet"]


async def test_a_device_can_not_be_heard_without_its_bridge(entry, ready, send, later):
    await send("diagnostics")
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    await later(hours=5)
    await send(topic=f"{BRIDGE}/availability", payload="online")
    await later(seconds=50)
    assert not device(entry)["quiet"]
    await later(seconds=20)
    assert device(entry)["quiet"]


async def test_only_a_device_that_never_sleeps_has_to_report_often(hass, entry, ready, send, later):
    """Both have no expire_after. One is behind the other, as an older bridge says it."""
    plug, button = "a10203040511", "a10203040512"
    await send(topic=f"homeassistant/device/espnow2mqtt_{plug}/config", payload=config("Plug"))
    await send(topic=f"homeassistant/device/espnow2mqtt_{button}/config", payload=config("Far"))

    def of(mac):
        devices = {d["mac"]: d for d in entry.runtime_data.snapshot()["devices"]}
        return devices[mac]["relay"], devices[mac]["quiet"]

    await send(topic=f"espnow2mqtt/{plug}/diagnostics", payload={"rssi": -50, "route": "Bridge"})
    await send(topic=f"espnow2mqtt/{button}/diagnostics", payload={"rssi": -50, "route": "Plug"})
    assert (of(plug), of(button)) == ((None, False), (plug, False))
    await later(minutes=11)
    assert (of(plug), of(button)) == ((None, True), (plug, False))
    await later(days=8)
    assert of(button) == (plug, True)

    await send(topic=f"espnow2mqtt/{button}/diagnostics", payload={"rssi": -50, "awake": True})
    await later(minutes=4)
    assert of(button) == (None, False)
    await later(minutes=2)
    assert of(button) == (None, True)

    # The bridge doesn't wait for longer either
    slow = config("Far", expire_after=3600)
    await send(topic=f"homeassistant/device/espnow2mqtt_{button}/config", payload=slow)
    await send(topic=f"espnow2mqtt/{button}/diagnostics", payload={"rssi": -50, "awake": True})
    assert of(button) == (None, False)
    await later(minutes=6)
    assert of(button) == (None, True)

    # The address counts more than the name
    named = {"rssi": -50, "route": "Plug", "relay": MAC}
    await send(topic=f"espnow2mqtt/{button}/diagnostics", payload=named)
    assert of(button) == (MAC, False)

    # Only a newer relay says how well it hears the device
    def signals():
        devices = {d["mac"]: d for d in entry.runtime_data.snapshot()["devices"]}
        return devices[button]["rssi"], devices[button]["relay_rssi"]

    assert signals() == (-50, None)
    await send(topic=f"espnow2mqtt/{button}/diagnostics", payload={**named, "relay_rssi": -72})
    assert signals() == (-50, -72)

    # Only a newer bridge says how many relays there are, and only sometimes it knows both
    def relays():
        devices = {d["mac"]: d for d in entry.runtime_data.snapshot()["devices"]}
        return devices[button]["relays"], devices[button]["first_relay"]

    assert relays() == (None, None)
    for first, known in (({}, None), ({"first_relay": MAC}, MAC), ({"first_relay": "a1"}, None)):
        two = {**named, "relays": 2, **first}
        await send(topic=f"espnow2mqtt/{button}/diagnostics", payload=two)
        assert relays() == (2, known)
        text = json.dumps(await diagnostics.async_get_config_entry_diagnostics(hass, entry))
        assert MAC not in text and button not in text

    # Then the signal is the one at the first relay. Older bridges only say it of the last one.
    for payload, signal in (({"relay_rssi": -52}, None), ({"first_relay_rssi": -64}, -64)):
        await send(topic=f"espnow2mqtt/{button}/diagnostics", payload={**two, **payload})
        assert signals() == (-50, signal)


async def test_a_line_of_the_log_of_a_device_is_in_the_activity(entry, ready, send):
    async def lines(**said):
        await send(topic=f"espnow2mqtt/{MAC}/log", payload=said)
        log = entry.runtime_data.snapshot()["activity"]
        return [(a["name"], a["level"], a["message"]) for a in log if a["type"] == "logged"]

    assert await lines(level="warning", text="sht4x: No answer") == [
        ("Test", "warning", "sht4x: No answer")
    ]
    assert len(await lines(level="error", text="sht4x: No answer")) == 2
    # What is for somebody with a cable, or from a bridge that is newer than this integration
    assert len(await lines(level="info", text="Started")) == 2
    assert len(await lines(level="warning")) == 2
    assert len(await lines(level="warning", text=7)) == 2
    # Good news that ESPHome has as a warning
    assert len(await lines(level="warning", text="component: sht4x cleared Warning flag")) == 2
    away = "component: espnow2mqtt_device set Warning flag: no bridge answers"
    assert len(await lines(level="warning", text=away)) == 2

    # A device says a line that stays true once an hour, and its line counts on
    first = entry.runtime_data.snapshot()["activity"][-2]
    assert first["level"] == "warning" and "times" not in first
    assert len(await lines(level="warning", text="sht4x: No answer")) == 2
    assert len(await lines(level="warning", text="sht4x: No answer")) == 2
    last = entry.runtime_data.snapshot()["activity"][-1]
    assert (last["level"], last["times"], last["since"]) == ("warning", 3, first["time"])
    assert len(await lines(level="warning", text="component: x set Warning flag: No answer")) == 3


async def test_the_page_gets_the_live_log_of_a_device(entry, ready, send):
    async def says(level, text):
        await send(topic=f"{BASE}/log", payload={"level": level, "text": text})
        return [(line["level"], line["text"]) for line in device(entry)["live_log"]["lines"]]

    # The device of these tests has no such switch
    assert device(entry)["live_log"] is None
    await described(send, live_log={"platform": "switch", "state_topic": f"{BASE}/state/live_log"})
    assert device(entry)["live_log"] == {"on": False, "lines": []}

    # A line that is only for somebody who reads along, while nobody does
    assert await says("debug", "sensor: Sending state 20.5") == []
    await send(topic=f"{BASE}/state/live_log", payload="ON")
    assert device(entry)["live_log"]["on"]
    assert await says("debug", "sensor: Sending state 20.5") == [
        ("debug", "sensor: Sending state 20.5")
    ]
    assert len(await says("warning", "sht4x: No answer")) == 2
    assert len(await says("moon", "From a newer bridge")) == 2
    # A warning is in the activity as well, the rest is not
    logged = [a for a in entry.runtime_data.snapshot()["activity"] if a["type"] == "logged"]
    assert [a["message"] for a in logged] == ["sht4x: No answer"]

    # The lines stay to read when it is off again, and only the last ones are kept
    await send(topic=f"{BASE}/state/live_log", payload="OFF")
    assert not device(entry)["live_log"]["on"]
    assert len(await says("info", "Not for anybody")) == 2
    await send(topic=f"{BASE}/state/live_log", payload="ON")
    for number in range(120):
        lines = await says("info", f"Line {number}")
    assert len(lines) == 100 and lines[-1] == ("info", "Line 119")


async def test_a_start_of_a_device_is_in_the_activity(entry, ready, send):
    async def starts(**said):
        await send(topic=f"espnow2mqtt/{MAC}/diagnostics", payload={"rssi": -50, **said})
        log = entry.runtime_data.snapshot()["activity"]
        return [(a["name"], a["message"]) for a in log if a["type"] == "started"]

    assert await starts() == []
    assert await starts(start="crash") == [("Test", "crash")]
    # The bridge says it once, so the next message is no second start
    assert await starts() == [("Test", "crash")]
    assert await starts(start="power") == [("Test", "crash"), ("Test", "power")]
    # From a bridge that is newer than this integration
    assert len(await starts(start="moon")) == 2
    assert len(await starts(start=7)) == 2

    # A device that crashes at every start keeps one line, which counts on
    assert await starts(start="crash") == [("Test", "crash"), ("Test", "power"), ("Test", "crash")]
    first = entry.runtime_data.snapshot()["activity"][-1]
    assert "times" not in first
    assert len(await starts(start="crash")) == 3
    assert len(await starts(start="crash")) == 3
    last = entry.runtime_data.snapshot()["activity"][-1]
    assert (last["times"], last["since"]) == (3, first["time"])


async def test_it_knows_how_long_a_device_is_awake(entry, ready, send):
    async def after(**said):
        await send(topic=f"espnow2mqtt/{MAC}/diagnostics", payload={"rssi": -50, **said})
        (device,) = (d for d in entry.runtime_data.snapshot()["devices"] if d["mac"] == MAC)
        return device["awake_ms"], device["wakes_every"]

    assert await after() == (None, None)
    assert await after(awake_ms=420, wakes_every_s=600) == (420, 600)
    # A bridge that has just started doesn't know it for some time
    assert await after() == (420, 600)
    assert await after(awake_ms=400) == (400, 600)
    # One wake that takes long doesn't change what is typical
    assert await after(awake_ms=3000) == (420, 600)
    assert await after(awake_ms=410) == (410, 600)
    # Somebody tries the button that wakes it, which says nothing about its usual day
    assert await after(awake_ms=410, wakes_every_s=2) == (410, None)
    # It wakes for a shorter time now
    for _ in range(6):
        await after(awake_ms=180)
    assert await after() == (180, None)
    # Its new firmware never sleeps
    assert await after(awake=True) == (None, None)
    assert await after(awake_ms=250) == (250, None)
    # Its firmware is too old for an average, so the page doesn't promise one
    assert not device(entry)["learns_wakes"]


async def test_a_wake_counts_once_for_how_long_a_device_is_awake(entry, ready, send):
    async def told(wakes, all_awake_ms, awake_ms):
        said = {"awake_ms": awake_ms, "wakes": wakes, "wakes_awake_ms": all_awake_ms}
        await send(topic=f"{BASE}/diagnostics", payload={"rssi": -50, **said})
        return device(entry)["awake_ms"]

    assert await told(1, 200, 200) == 200
    assert await told(2, 420, 220) == 200
    # The bridge says it again, such as after a minute
    for _ in range(3):
        assert await told(2, 420, 220) == 200
    # It counts from zero again after an update, and then can't find its bridge once
    assert await told(1, 210, 210) == 210
    assert await told(2, 5210, 5000) == 210


async def test_one_long_wake_after_an_update_does_not_change_what_is_usual(entry, ready, send):
    # Just after its first start, there is nothing else to compare with
    for wakes, all_awake_ms, awake_ms in ((1, 400, 400), (3, 6400, 3000)):
        said = {"awake_ms": awake_ms, "wakes": wakes, "wakes_awake_ms": all_awake_ms}
        await send(topic=f"{BASE}/diagnostics", payload={"rssi": -50, **said})
        assert device(entry)["awake_ms"] == 400


async def test_the_average_of_the_last_days_holds(entry, ready, send, later):
    wakes = awake_ms = 0

    async def told(each=400, hours=8):
        nonlocal wakes, awake_ms
        await later(hours=hours)
        wakes, awake_ms = wakes + 16, awake_ms + 16 * each
        said = {"awake_ms": each, "wakes": wakes, "wakes_awake_ms": awake_ms}
        await send(topic=f"{BASE}/diagnostics", payload={"rssi": -50, **said})
        return device(entry)["wakes_every"], device(entry)["awake_ms"]

    for _ in range(6):
        usual = await told()
    assert usual == (1800, 400)
    assert not device(entry)["learns_wakes"]
    # An update that failed kept it awake for minutes
    assert await told(20000) == usual
    assert await told() == usual
    # It counts from zero again after an update that worked, or with a new battery some days later
    wakes = awake_ms = 0
    assert await told(hours=100) == usual
    assert await told() == usual
    # Its new firmware takes longer each time, which shows after three times
    assert (await told(4000))[1] < 1000
    await told(4000)
    assert (await told(4000))[1] == 4000
    assert device(entry)["learns_wakes"]


async def test_it_knows_how_often_a_device_wakes_over_days(entry, ready, send, later):
    wakes = awake_ms = 0

    async def told(count, each=400, **more):
        nonlocal wakes, awake_ms
        wakes, awake_ms = wakes + count, awake_ms + count * each
        said = {"awake_ms": each, "wakes": wakes, "wakes_awake_ms": awake_ms, **more}
        await send(topic=f"{BASE}/diagnostics", payload={"rssi": -50, **said})
        return device(entry)["wakes_every"], device(entry)["awake_ms"]

    # Right after the setup, somebody presses its button again and again
    assert await told(1) == (None, 400)
    assert await told(200, wakes_every_s=1) == (None, 400)
    # Then it is a door that opens now and then, next to a timer of an hour
    for typical in (400, 400, 500):
        await later(hours=8)
        assert await told(12, 500) == (None, typical)
        assert device(entry)["learns_wakes"]
    await later(hours=8)
    assert await told(12, 500) == (8 * 3600 / 12, 500)
    assert not device(entry)["learns_wakes"]
    # The bridge says it again after a minute, and one that has just started doesn't know it
    await later(hours=3)
    assert await told(0) == (2400, 500)
    await send(topic=f"{BASE}/diagnostics", payload={"rssi": -50})
    assert device(entry)["wakes_every"] == 2400
    # A busy hour counts, but not for much
    assert await told(16, 500, wakes_every_s=2) == (round(27 * 3600 / 52), 500)

    # After some days, it counts only the last week, and keeps no more than it needs
    for _ in range(40):
        await later(hours=6)
        every, _ = await told(3)
    assert every == 7200
    (contact,) = entry.runtime_data._contacts.values()
    assert len(contact.totals) < 35

    # A new battery starts from zero, but the device wakes as before
    wakes = awake_ms = 0
    await later(hours=30)
    assert await told(1) == (7200, 400)
    await later(hours=6)
    assert await told(3) == (7200, 400)
    assert not device(entry)["learns_wakes"]


async def test_it_learns_how_often_a_device_wakes_after_another_sleep_time(
    entry, ready, send, later
):
    wakes = 0

    async def reports(times, minutes):
        nonlocal wakes
        for _ in range(times):
            await later(minutes=minutes)
            wakes += 1
            said = {"awake_ms": 400, "wakes": wakes, "wakes_awake_ms": wakes * 400}
            await send(topic=f"{BASE}/diagnostics", payload={"rssi": -50, **said})
        return device(entry)["wakes_every"]

    assert await reports(300, 10) == 600
    # The device doesn't restart for this
    await reports(3, 60)
    await reports(1, 25)  # its door opened, so its interval isn't clear for some time
    await reports(1, 35)
    assert device(entry)["interval"] == 600
    await reports(1, 60)
    assert device(entry)["interval"] is None
    assert await reports(6, 60) == 3600
    assert await reports(40, 60) == 3600
    # A little more or less is only the clock of the chip
    (contact,) = entry.runtime_data._contacts.values()
    known = len(contact.totals)
    await reports(10, 63)
    assert len(contact.totals) >= known
    # And back, which takes until most of the last reports came sooner
    assert await reports(6, 10) == 600
    assert await reports(200, 10) == 600


async def test_a_device_that_wakes_at_regular_times_is_missed_sooner(entry, ready, send, later):
    async def report(hours):
        await later(hours=hours)
        # A report is more than one message
        await send(topic=f"{BASE}/diagnostics", payload={"rssi": -50})
        await send(topic=f"{BASE}/state/value", payload="OFF")

    await send(topic=CONFIG, payload=config("Leak", platform="binary_sensor"))
    await send(topic=f"{BASE}/diagnostics", payload={"rssi": -50})
    for hours in (6, 6.1, 1, 6, 5.9):  # it also reports when its contact moves
        await report(hours)
    assert device(entry)["interval"] is None
    await later(hours=20)
    assert not device(entry)["quiet"]
    for hours in (0.5, 6):
        await report(hours)
    assert device(entry)["interval"] == pytest.approx(6.1 * 3600, abs=20)
    # One long silence before makes it more patient
    await later(hours=29)
    assert not device(entry)["quiet"]
    await later(hours=3)
    assert device(entry)["quiet"]


async def test_a_button_is_not_missed(entry, ready, send, later):
    await send(topic=CONFIG, payload=config("Button", platform="event"))
    for hours in (0, 0.1, 9, 0.3, 12, 2, 0.02, 7, 14, 1, 24, 0.5):
        await later(hours=hours)
        await send(topic=f"{BASE}/event/value", payload={"event_type": "press"})
    assert device(entry)["interval"] is None
    await later(days=6)
    assert not device(entry)["quiet"]
    await later(days=2)
    assert device(entry)["quiet"]


async def test_a_low_battery_is_reported_once(entry, ready, send):
    await send(topic=CONFIG, payload=config("Test", device_class="battery"))
    for level in ("16", "unknown", "nan", "14", "15", "13", "20", "9"):
        await send(topic=f"{BASE}/state/value", payload=level)
    log = entry.runtime_data.snapshot()["activity"]
    assert [(a["type"], a["message"]) for a in log] == [("low_battery", "14"), ("low_battery", "9")]


async def test_a_battery_that_only_says_if_it_is_low(entry, ready, send):
    low = config("Test", platform="binary_sensor", device_class="battery")
    await send(topic=CONFIG, payload=low)
    for payload in ("OFF", "ON", "None", "ON", "ON", "OFF", "ON"):
        await send(topic=f"{BASE}/state/value", payload=payload)
    log = [a for a in entry.runtime_data.snapshot()["activity"] if a["type"] == "low_battery"]
    assert [a.get("message") for a in log] == [None, None]


# The same problems outside of the page


@pytest.fixture
def repairs(hass):
    def repairs():
        issues = ir.async_get(hass).issues.values()
        return {
            (i.translation_key, (i.translation_placeholders or {}).get("name"))
            for i in issues
            if i.domain == DOMAIN and i.active
        }

    return repairs


async def test_repairs_wait_an_hour_for_a_silent_device(entry, ready, send, later, repairs):
    await send("diagnostics")
    await later(minutes=30)
    assert device(entry)["quiet"]
    assert repairs() == set()
    await later(minutes=40)
    assert repairs() == {("silent", "Test")}
    await send("diagnostics")
    await later(seconds=10)
    assert repairs() == set()


async def test_the_name_of_a_device_is_no_markdown_in_repairs(hass, ready, send, later, repairs):
    name = "[Fix it](https://example.com) ![](https://example.com/seen)"
    await send(topic=CONFIG, payload=config(name, expire_after=60))
    await send("diagnostics")
    await later(hours=2)
    await later(seconds=10)
    assert repairs() == {("silent", name)}  # the title is only text
    (issue,) = [i for i in ir.async_get(hass).issues.values() if i.domain == DOMAIN]
    texts = json.loads(TRANSLATIONS.read_text())["issues"]
    for text in texts.values():
        # One with a dialog has its description there
        dialog = text.get("fix_flow", {}).get("step", {}).get("confirm", text)
        assert "{name}" not in dialog["description"]
    shown = texts["silent"]["description"].format(**issue.translation_placeholders)
    assert r"\[Fix it\]\(https\:" in shown
    assert r"\!\[\]\(" in shown


@pytest.mark.parametrize(
    ("options", "works"),
    [
        ({"discovery": True, "discovery_prefix": "homeassistant"}, True),
        ({"discovery": False}, False),
        ({"discovery_prefix": "ha"}, False),
    ],
)
async def test_it_says_when_home_assistant_finds_no_devices(
    hass, entry, ready, later, repairs, options, works
):
    (broker,) = hass.config_entries.async_entries("mqtt")
    hass.config_entries.async_update_entry(broker, options=options)
    await hass.async_block_till_done()
    await later(seconds=10)
    assert entry.runtime_data.snapshot()["finds_devices"] is works
    assert repairs() == (set() if works else {("no_discovery", None)})


async def test_repairs_name_the_relay_and_not_what_is_behind_it(ready, send, later, repairs):
    plug, far = "a10203040511", "a10203040512"
    for mac, name in ((plug, "Plug"), (far, "Far")):
        payload = config(name, expire_after=60)
        await send(topic=f"homeassistant/device/espnow2mqtt_{mac}/config", payload=payload)
    await send(topic=f"espnow2mqtt/{plug}/diagnostics", payload={"rssi": -50, "route": "Bridge"})
    through = {"rssi": -50, "route": "Plug", "relay": plug}
    await send(topic=f"espnow2mqtt/{far}/diagnostics", payload=through)
    await later(hours=2)  # the integration notices it first, and then waits
    await later(seconds=10)
    assert repairs() == {("silent_relay", "Plug")}


async def test_repairs_show_an_offline_bridge_and_not_its_devices(ready, send, later, repairs):
    await send("diagnostics")
    await later(minutes=2)
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    await later(minutes=50)
    assert repairs() == set()
    await later(minutes=20)
    assert repairs() == {("bridge_offline", "ESP-NOW Bridge")}
    await send(topic=f"{BRIDGE}/availability", payload="online")
    await later(seconds=10)
    assert repairs() == set()  # the device gets time to report


async def test_a_broker_that_was_away_gives_devices_time_to_report(
    hass, mqtt_mock, entry, ready, send, later, repairs
):
    await send("diagnostics")
    mqtt_mock.connected = False
    async_dispatcher_send(hass, MQTT_CONNECTION_STATE, False)
    await later(hours=3)
    assert not entry.runtime_data.snapshot()["mqtt_connected"]
    assert (activity(entry), repairs()) == (["broker_gone"], set())

    mqtt_mock.connected = True
    async_dispatcher_send(hass, MQTT_CONNECTION_STATE, True)
    await later(minutes=30)
    assert device(entry)["quiet"]
    assert repairs() == set()
    await later(minutes=40)
    assert repairs() == {("silent", "Test")}


async def test_repairs_show_a_low_battery_until_they_are_turned_off(
    hass, entry, ready, send, later, repairs
):
    await send(topic=CONFIG, payload=config("Test", device_class="battery"))
    await send(topic=f"{BASE}/state/value", payload="9")
    await later(seconds=10)
    assert repairs() == {("low_battery", "Test")}

    form = await hass.config_entries.options.async_init(entry.entry_id)
    await hass.config_entries.options.async_configure(form["flow_id"], {"report_problems": False})
    await hass.async_block_till_done()
    await send(topic=CONFIG, payload=config("Test", device_class="battery"), retain=True)
    await later(seconds=10)
    assert repairs() == set()


async def test_repairs_drop_a_battery_that_new_firmware_leaves_out(ready, send, later, repairs):
    await send(topic=CONFIG, payload=config("Test", device_class="battery"))
    await send(topic=f"{BASE}/state/value", payload="9")
    await send(topic=CONFIG, payload=config("Test", device_class="battery"))
    await later(seconds=10)
    assert repairs() == {("low_battery", "Test")}
    await send(topic=CONFIG, payload=config("Test"))
    await later(seconds=10)
    assert repairs() == set()


async def test_a_message_that_only_removes_entities_leaves_the_rest(
    entry, ready, send, later, repairs
):
    full = config("Test", device_class="battery")
    await send(topic=CONFIG, payload=full)
    await send(topic=f"{BASE}/state/value", payload="9")
    known = device(entry)
    removal = json.loads(full) if isinstance(full, str) else dict(full)
    removal["components"] = {"old": {"platform": "switch"}}
    await send(topic=CONFIG, payload=removal)
    assert device(entry) == known
    await later(seconds=10)
    assert repairs() == {("low_battery", "Test")}


async def test_a_second_bridge(entry, ready, send):
    await send(topic="espnow2mqtt/garage/availability", payload="online")
    config = json.dumps(
        {
            "device": {"name": "Gate"},
            "availability_topic": "espnow2mqtt/garage/availability",
            "components": {},
        }
    )
    await send(topic="homeassistant/device/espnow2mqtt_a1020304aaaa/config", payload=config)
    snapshot = entry.runtime_data.snapshot()
    assert [b["name"] for b in snapshot["bridges"]] == ["bridge", "garage"]
    assert {d["name"]: d["bridge"] for d in snapshot["devices"]} == {
        "Test": "bridge",
        "Gate": "garage",
    }


# Pairing


async def test_pairing(entry, ready, send):
    pairing = lambda: bridge(entry)["pairing"]  # noqa: E731
    await send(topic=f"{BRIDGE}/state", payload=state("OFF", "timeout"), retain=True)
    assert pairing()["status"] == "idle"

    # The result of the last time stays in the message until something happens
    await send(topic=f"{BRIDGE}/state", payload=state("ON", "refused", MAC, "TooFarAway"))
    assert (pairing()["status"], pairing()["message"]) == ("open", None)
    assert PERMIT_JOIN_SECONDS - 2 <= pairing()["ends_in"] <= PERMIT_JOIN_SECONDS

    await send(topic=f"{BRIDGE}/state", payload=state("ON", "refused", MAC, "TooFarAway"))
    assert (pairing()["status"], pairing()["message"]) == ("open", "TooFarAway")

    await send(topic=f"{BRIDGE}/state", payload=state("OFF", "paired", MAC))
    assert (pairing()["status"], pairing()["device"], pairing()["message"]) == ("paired", MAC, None)
    await send(topic=f"{BRIDGE}/state", payload=state("OFF", "paired", MAC, "BadKey"))
    assert (pairing()["status"], pairing()["message"]) == ("paired", "BadKey")
    assert [a["type"] for a in entry.runtime_data.snapshot()["activity"]] == ["paired"]


@pytest.mark.parametrize("last", ["availability", "state"])
async def test_a_bridge_without_power_does_not_pair(entry, send, last):
    # The broker keeps its last state, and has no fixed order
    kept = {"availability": "offline", "state": state("ON")}
    for name in sorted(kept, key=lambda name: name == last):
        await send(topic=f"{BRIDGE}/{name}", payload=kept[name], retain=True)
    assert bridge(entry)["pairing"]["status"] == "cancelled"
    await send(topic=f"{BRIDGE}/availability", payload="online")
    await send(topic=f"{BRIDGE}/state", payload=state("ON"))
    assert bridge(entry)["pairing"]["status"] == "open"


@pytest.mark.parametrize("result", ["timeout", "cancelled", "refused"])
async def test_pairing_without_a_device(entry, ready, send, result):
    await send(topic=f"{BRIDGE}/state", payload=state("ON"))
    await send(topic=f"{BRIDGE}/state", payload=state("OFF", result))
    assert bridge(entry)["pairing"]["status"] == result


async def test_nobody_knows_when_an_older_pairing_ends(entry, ready, send):
    await send(topic=f"{BRIDGE}/state", payload=state("ON"), retain=True)
    assert bridge(entry)["pairing"]["status"] == "open"
    assert bridge(entry)["pairing"]["ends_in"] is None


async def test_a_bridge_that_restarts_stops_pairing(entry, ready, send):
    await send(topic=f"{BRIDGE}/state", payload=state("ON"))
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    assert bridge(entry)["pairing"]["status"] == "cancelled"


# The page's commands


@pytest.fixture
async def ws(hass, entry, ready, hass_ws_client):
    client = await hass_ws_client(hass)

    async def call(kind, **more):
        await client.send_json_auto_id({"type": f"{DOMAIN}/{kind}", **more})
        return await client.receive_json()

    call.client = client
    return call


async def test_the_page_hears_of_changes(hass, entry, ws, send):
    assert (await ws("subscribe"))["success"]
    first = (await ws.client.receive_json())["event"]
    assert first["loaded"]
    assert first["devices"][0]["last_seen"] is None
    await send("diagnostics")
    while not (event := (await ws.client.receive_json())["event"])["devices"][0]["rssi"]:
        pass
    assert event["devices"][0]["rssi"] == -61
    await hass.config_entries.async_unload(entry.entry_id)
    while (await ws.client.receive_json())["event"]["loaded"]:
        pass


async def test_the_page_sees_live_how_well_a_device_is_heard(hass, ws, send, mqtt_mock):
    mqtt_mock.async_publish.reset_mock()
    ask = (f"{BASE}/set/e2m_place", "ON")
    subscription = await ws("find_place", mac=MAC)
    assert subscription["success"]
    assert published(mqtt_mock) == [ask]

    await send(topic=f"{BASE}/place", payload={"diagnostics": None, "asked": 0, "answers": 0})
    event = (await ws.client.receive_json())["event"]
    assert event == {
        "heard": None,
        "asked": 0,
        "answers": 0,
        "per_second": None,
        "fastest": None,
        "way": None,
        "can_try": False,
    }
    heard = {"rssi": -40, "loss": None, "route": "Plug", "relay": "246f28a1b2c4", "relay_rssi": -71}
    place = {"diagnostics": heard, "asked": 10, "answers": 9, "per_second": 2, "way": None}
    place["fastest"] = 4
    await send(topic=f"{BASE}/place", payload=place)
    event = (await ws.client.receive_json())["event"]
    assert event["heard"]["relay_rssi"] == -71
    assert event["heard"]["route"] == "Plug"
    assert (event["asked"], event["answers"], event["per_second"]) == (10, 9, 2)
    assert event["can_try"]
    assert event["fastest"] == 4

    # The bridge needs it again and again, until the page is closed
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=6))
    await hass.async_block_till_done()
    assert published(mqtt_mock) == [ask, ask]
    await ws.client.send_json_auto_id(
        {"type": "unsubscribe_events", "subscription": subscription["id"]}
    )
    assert (await ws.client.receive_json())["success"]
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=20))
    await hass.async_block_till_done()
    assert published(mqtt_mock) == [ask, ask]

    assert (await ws("find_place", mac=MAC, per_second=1))["success"]
    assert published(mqtt_mock) == [ask, ask, (f"{BASE}/set/e2m_place", "SLOW")]
    mqtt_mock.async_publish.reset_mock()
    assert (await ws("find_place", mac=MAC, way="auto"))["success"]
    assert (await ws("find_place", mac=MAC, way="direct", per_second=4))["success"]
    assert published(mqtt_mock) == [(ask[0], "ON auto"), (ask[0], "FAST direct")]
    assert (await ws("find_place", mac=MAC, per_second=3))["error"]["code"] == "invalid_format"
    answer = await ws("find_place", mac=MAC, way="246f28a1b2ff")
    assert answer["error"]["translation_key"] == "invalid_connection"

    await send(topic=f"{BRIDGE}/availability", payload="offline")
    assert (await ws("find_place", mac=MAC))["error"]["translation_key"] == "bridge_offline"


async def test_long_range_mode_of_the_bridge(entry, send, ws, mqtt_mock):
    await send(topic=f"{BRIDGE}/health", payload='{"long_range":false}')
    assert bridge(entry)["health"] == {"long_range": False}
    mqtt_mock.async_publish.reset_mock()
    assert (await ws("set_long_range", bridge="bridge", on=True))["success"]
    assert (await ws("set_long_range", bridge="bridge", on=False))["success"]
    topic = f"{BRIDGE}/set/long_range"
    assert published(mqtt_mock) == [(topic, "ON"), (topic, "OFF")]
    answer = await ws("set_long_range", bridge="nope", on=True)
    assert answer["error"]["translation_key"] == "unknown_bridge"


async def test_the_pairing_code_goes_first(ws, mqtt_mock):
    mqtt_mock.async_publish.reset_mock()
    assert (await ws("pair", bridge="bridge", code="s3cret"))["success"]
    assert (await ws("stop_pairing", bridge="bridge"))["success"]
    assert published(mqtt_mock) == [
        (f"{BRIDGE}/set/pairing_code", "s3cret"),
        (f"{BRIDGE}/set/permit_join", "ON"),
        (f"{BRIDGE}/set/permit_join", "OFF"),
    ]
    assert not (await ws("pair", bridge="bridge", code="ä" * 17))["success"]
    assert (await ws("pair", bridge="nope"))["error"]["translation_key"] == "unknown_bridge"


async def test_the_code_can_come_after_the_device_asked(entry, ready, ws, send):
    pairing = lambda: bridge(entry)["pairing"]  # noqa: E731
    await send(topic=f"{BRIDGE}/state", payload=state("ON", ""))
    needs_code = state("ON", "refused", MAC, "NeedsCode")
    await send(topic=f"{BRIDGE}/state", payload=needs_code)
    assert (pairing()["status"], pairing()["message"]) == ("open", "NeedsCode")

    entry.runtime_data._bridges["bridge"].pairing.ends_at -= 100
    assert (await ws("pair", bridge="bridge", code="204816"))["success"]
    assert PERMIT_JOIN_SECONDS - 2 <= pairing()["ends_in"] <= PERMIT_JOIN_SECONDS
    # The bridge still says what happened last
    with_code = {**needs_code, "pairing_code": "set"}
    await send(topic=f"{BRIDGE}/state", payload=with_code)
    assert (pairing()["status"], pairing()["message"]) == ("open", None)


async def test_nothing_goes_to_a_bridge_that_is_offline(ws, send, mqtt_mock):
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    mqtt_mock.async_publish.reset_mock()
    for command in (ws("pair", bridge="bridge"), ws("forget", mac=MAC)):
        assert (await command)["error"]["translation_key"] == "bridge_offline"
    assert published(mqtt_mock) == []


async def test_a_device_deleted_in_home_assistant_is_forgotten(hass, entry, ready, mqtt_mock):
    forget = (f"{BASE}/set/e2m_forget", "PRESS")
    registry = dr.async_get(hass)
    registry.async_remove_device(device(entry)["device_id"])
    await hass.async_block_till_done()
    assert published(mqtt_mock).count(forget) == 1


async def test_a_device_that_goes_by_itself_is_not_forgotten_again(
    hass, entry, ready, send, mqtt_mock
):
    device_id = device(entry)["device_id"]
    await send(topic=CONFIG, payload="")
    assert dr.async_get(hass).async_get(device_id) is None

    # Nor if nobody could tell the bridge, or if MQTT goes with all its devices
    await send("device")
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    dr.async_get(hass).async_remove_device(device(entry)["device_id"])
    await hass.async_block_till_done()
    await send("device")
    await send(topic=f"{BRIDGE}/availability", payload="online")
    device_id = device(entry)["device_id"]
    await hass.config_entries.async_remove(hass.config_entries.async_entries("mqtt")[0].entry_id)
    await hass.async_block_till_done()
    assert dr.async_get(hass).async_get(device_id) is None
    assert not [topic for topic, _ in published(mqtt_mock) if topic.endswith("e2m_forget")]


async def test_forget_waits_for_the_bridge(hass, entry, ws, mqtt_mock, monkeypatch):
    assert (await ws("forget", mac=MAC))["result"] == {"confirmed": False}
    assert (f"{BASE}/set/e2m_forget", "PRESS") in published(mqtt_mock)
    assert device(entry)

    monkeypatch.setattr(hub_module, "FORGET_TIMEOUT", 5)

    async def forget(topic, *_, **__):
        if topic.endswith("e2m_forget"):
            async_fire_mqtt_message(hass, CONFIG, "")

    mqtt_mock.async_publish.side_effect = forget
    assert (await ws("forget", mac=MAC))["result"] == {"confirmed": True}
    assert entry.runtime_data.snapshot()["devices"] == []
    assert (await ws("forget", mac=MAC))["error"]["translation_key"] == "unknown_device"


async def test_removing_a_device_clears_its_messages(ws, mqtt_mock):
    mqtt_mock.async_publish.reset_mock()
    assert (await ws("remove_device", mac=MAC))["success"]
    cleared = published(mqtt_mock)
    assert cleared[0] == (CONFIG, "")
    assert (f"{BASE}/state/level", "") in cleared
    others = {topic for topic, _ in cleared if not topic.startswith(f"{BASE}/state/")}
    keys = ("update", "watch", "owner", "reachable", "actions", "radio")
    assert others == {CONFIG, *(f"{BASE}/{key}" for key in keys)}


@pytest.mark.parametrize(
    ("said", "firmware", "library"),
    [
        ("ESPHome 2026.12.2 (espnow2mqtt 0.8.0)", "ESPHome 2026.12.2", "0.8.0"),
        ("1.2 (beta) (espnow2mqtt 0.8.0)", "1.2 (beta)", "0.8.0"),
        ("espnow2mqtt 0.8.0", "", "0.8.0"),
        ("2026.12.2", "2026.12.2", ""),  # an older device
    ],
)
async def test_the_version_of_the_library_in_a_device(
    entry, send, messages, said, firmware, library
):
    ((topic, config),) = [m for m in messages["device"] if m[0] == CONFIG]
    config = json.loads(config) if isinstance(config, str) else config
    changed = {**config, "device": {**config["device"], "sw_version": said}}
    await send(topic=topic, payload=changed, retain=True)
    assert device(entry)["sw_version"] == firmware
    assert device(entry)["library"] == library


async def test_firmware_updates(entry, ws, send, messages, mqtt_mock):
    def update():
        return device(entry)["update"]

    assert update() is None
    await send("update_failed", retain=True)
    assert update() == {
        "installed": "1.2.0 (build 4)",
        "latest": "1.3.0 (build 5)",
        "in_progress": False,
        "percent": None,
        "problem": "No room",
        "product": "garden_sensor",
    }
    assert (await ws("install", mac=MAC))["success"]
    assert published(mqtt_mock)[-1] == (f"{BASE}/set/e2m_update", "INSTALL")

    await send("update_runs")
    assert (update()["in_progress"], update()["percent"]) == (True, 40)
    assert device(entry)["last_seen"] is None  # the bridge can say it without the device
    assert activity(entry) == []
    await send("update_failed")
    await send("update_failed")
    assert activity(entry) == ["update_failed"]
    await send("update_none")
    assert update()["latest"] == update()["installed"]
    status = {"installed_version": "1.3.0 (build 5)", "latest_version": "1.3.0 (build 5)"}
    await send(topic=f"{BASE}/update", payload=status)
    assert activity(entry) == ["update_failed", "updated"]

    # One without a description has no name to show
    for build in ("4", "5"):
        await send(topic="espnow2mqtt/a10203040599/update", payload={"installed_version": build})
    assert activity(entry) == ["update_failed", "updated"]

    assert (await ws("remove_device", mac=MAC))["success"]
    assert (f"{BASE}/update", "") in published(mqtt_mock)
    await send(topic=f"{BASE}/update")
    assert update() is None


async def test_the_firmware_itself_stays_on_the_broker(entry, ready, mqtt_mock):
    subscribed = [call.args[0] for call in mqtt_mock.async_subscribe.call_args_list]
    assert "espnow2mqtt/+/update" in subscribed
    assert "espnow2mqtt/#" not in subscribed


async def test_removing_a_bridge_needs_it_offline(entry, ws, send, mqtt_mock):
    assert (await ws("remove_bridge", name="bridge"))["error"]["translation_key"] == "bridge_online"
    await send(topic=f"{BRIDGE}/availability", payload="offline")
    mqtt_mock.async_publish.reset_mock()
    assert (await ws("remove_bridge", name="bridge"))["success"]
    assert (f"{BRIDGE}/availability", "") in published(mqtt_mock)
    await send(topic=f"{BRIDGE}/availability", payload="")
    assert entry.runtime_data.snapshot()["bridges"] == []


async def test_only_administrators_get_in(hass, entry, hass_ws_client, hass_read_only_access_token):
    client = await hass_ws_client(hass, hass_read_only_access_token)
    commands = [
        {"type": f"{DOMAIN}/subscribe"},
        {"type": f"{DOMAIN}/pair", "bridge": "bridge"},
        {"type": f"{DOMAIN}/stop_pairing", "bridge": "bridge"},
        {"type": f"{DOMAIN}/set_long_range", "bridge": "bridge", "on": True},
        {"type": f"{DOMAIN}/forget", "mac": MAC},
        {"type": f"{DOMAIN}/remove_device", "mac": MAC},
        {"type": f"{DOMAIN}/remove_bridge", "name": "bridge"},
        {"type": f"{DOMAIN}/set_led", "bridge": "bridge", "pin": 8},
        {"type": f"{DOMAIN}/find_place", "mac": MAC},
        {"type": f"{DOMAIN}/firmware_key"},
        {"type": f"{DOMAIN}/create_firmware_key"},
        {"type": f"{DOMAIN}/set_firmware_key", "key": "key"},
        {"type": f"{DOMAIN}/change_links", "bridge": "bridge"},
    ]
    for command in commands:
        await client.send_json_auto_id(command)
        assert (await client.receive_json())["error"]["code"] == "unauthorized"


async def test_the_page_never_gets_what_home_assistant_cannot_send(entry, ready, send, messages):
    # Python reads half a character and any number, and one of them would break the whole page
    config = json.loads(dict(messages["device"])[CONFIG])
    name = config["device"]["name"]
    config["device"]["name"] = "\ud83d"
    await send(topic=CONFIG, payload=json.dumps(config), retain=True)
    await send(topic=f"{BASE}/diagnostics", payload=f'{{"rssi":{2**70},"loss":0}}')
    json_bytes(entry.runtime_data.snapshot())
    assert device(entry)["name"] == name


async def test_diagnostics_have_no_addresses_and_names(hass, entry, ready, send):
    new = "aabbccddeeff"
    await send(topic=f"{BRIDGE}/state", payload=state("ON"))
    await send(topic=f"{BRIDGE}/state", payload=state("OFF", "paired", MAC))
    await send(topic=f"{BRIDGE}/state", payload=state("ON"))
    await send(topic=f"{BRIDGE}/state", payload=state("OFF", "refused", new, "TooFarAway"))
    await send(topic=f"{BASE}/event/button", payload={"event_type": "hold"})
    await send(topic=f"{BRIDGE}/availability", payload="offline")

    shown = json.dumps(entry.runtime_data.snapshot())
    text = json.dumps(await diagnostics.async_get_config_entry_diagnostics(hass, entry))
    for private in (MAC, new, "Test", '"bridge"', "ESP-NOW Bridge"):
        assert private in shown
    text = text.replace('"bridge": "**REDACTED**"', "")
    for private in (MAC, new, "Test", '"bridge"', "ESP-NOW Bridge"):
        assert private not in text
    assert "ESP32-C3" in text


# What ESPHome leaves on MQTT


@pytest.fixture
async def says_esphome(hass, send):
    """Publish what ESPHome's MQTT client keeps on the broker about a board."""

    class Flow(ConfigFlow):
        async def async_step_mqtt(self, discovery_info):
            if "mac" not in discovery_info.payload:
                return self.async_abort(reason="mqtt_missing_mac")
            mac = json.loads(discovery_info.payload)["mac"]
            await self.async_set_unique_id(dr.format_mac(str(mac)))
            return self.async_show_form(step_id="mqtt")

    mock_integration(hass, MockModule("esphome"))
    mock_platform(hass, "esphome.config_flow", None)

    async def says_esphome(name="attic", mac="a10203040506", network="wifi"):
        await send(
            topic=f"esphome/discover/{name}",
            payload=json.dumps({"ip": "192.0.2.7", "name": name, "mac": mac, "network": network}),
            retain=True,
        )

    with mock_config_flow("esphome", Flow):
        yield says_esphome


def cleared(mqtt_mock):
    published = [c.args[:4] for c in mqtt_mock.async_publish.mock_calls]
    return ("esphome/discover/attic", "", 1, True) in published


async def test_a_board_that_became_a_device(hass, ready, send, later, says_esphome, mqtt_mock):
    """ESPHome's integration would offer it again after each restart of Home Assistant."""
    flows = hass.config_entries.flow
    await send("diagnostics")
    await later(seconds=1)
    await says_esphome()
    await says_esphome(name="porch", mac="a10203040507")
    await later(seconds=10)
    assert len(flows.async_progress_by_handler("esphome")) == 2
    assert not cleared(mqtt_mock)  # it can be on Wi-Fi since then
    await send("diagnostics")
    await later(seconds=10)
    assert cleared(mqtt_mock)
    (left,) = flows.async_progress_by_handler("esphome")
    assert left["context"]["unique_id"] == "a1:02:03:04:05:07"


@pytest.mark.parametrize(
    "board", [{"mac": "a10203040599"}, {"network": "ethernet"}, {"mac": 5}, {"mac": "x"}]
)
async def test_a_board_that_esphome_can_reach(ready, send, later, says_esphome, mqtt_mock, board):
    await says_esphome(**board)
    await later(seconds=1)
    await send("diagnostics")
    await later(seconds=10)
    assert not cleared(mqtt_mock)


async def test_no_board_in_a_message_of_esphome(ready, send, later, says_esphome, mqtt_mock):
    await says_esphome()
    for payload in ("[]", "no", ""):
        await send(topic="esphome/discover/attic", payload=payload)
    await later(seconds=1)
    await send("diagnostics")
    await later(seconds=10)
    assert not cleared(mqtt_mock)
