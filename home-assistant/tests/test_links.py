"""What a button controls without Home Assistant: the list that the page makes for the bridge."""

import json
import os
import subprocess

import pytest
from pytest_homeassistant_custom_component.common import MockConfigEntry, async_fire_mqtt_message

from custom_components.espnow2mqtt.const import DOMAIN
from custom_components.espnow2mqtt.links import FORMAT, commands_for

BUTTON, LAMP = "a10203040506", "a20203040506"
MARK, OTHER_MARK = "0123456789abcdef", "fedcba9876543210"
BRIDGE = "espnow2mqtt/bridge"
PRESS = {"mac": BUTTON, "event": "button", "event_type": "long press"}
LIGHT = {"target": LAMP, "control": "light"}


@pytest.fixture
def expected_lingering_timers():
    return True  # Home Assistant's MQTT client keeps a periodic timer


def dump(*args):
    return subprocess.run([os.environ["DUMP_MESSAGES"], *args], capture_output=True, text=True).stdout


async def send(hass, topic, payload):
    text = payload if isinstance(payload, str) else json.dumps(payload)
    async_fire_mqtt_message(hass, topic, text)
    await hass.async_block_till_done()


async def describe(hass, mac, name, components, bridge="bridge"):
    config = {
        "device": {"name": name},
        "availability_topic": f"espnow2mqtt/{bridge}/availability",
        "components": {k: {"unique_id": k, "name": k, **c} for k, c in components.items()},
    }
    await send(hass, f"homeassistant/device/espnow2mqtt_{mac}/config", config)


async def own(hass, mac, mark):
    await send(hass, f"espnow2mqtt/{mac}/owner", f"b10203040506 5 {mark}")


@pytest.fixture
async def entry(hass, enable_custom_integrations, mqtt_mock, hass_storage):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await send(hass, f"{BRIDGE}/availability", "online")
    await send(hass, f"{BRIDGE}/health", {"max_links": 2})
    await describe(
        hass, BUTTON, "Button", {"button": {"platform": "event", "event_types": ["long press"]}}
    )
    await describe(
        hass,
        LAMP,
        "Lamp",
        {
            "light": {"platform": "light"},
            "relay": {"platform": "switch"},
            "blind": {"platform": "cover", "payload_stop": None},
            "garage": {"platform": "cover", "device_class": "garage"},
            "door": {"platform": "lock"},
        },
    )
    await own(hass, BUTTON, MARK)
    await own(hass, LAMP, OTHER_MARK)
    return entry


@pytest.fixture
async def set_link(hass, entry, hass_ws_client):
    client = await hass_ws_client(hass)

    async def set_link(command, **where):
        message = {"type": f"{DOMAIN}/set_link", **PRESS, **LIGHT, **where, "command": command}
        await client.send_json_auto_id(message)
        answer = await client.receive_json()
        return None if answer["success"] else answer["error"]["translation_key"]

    return set_link


def shown(entry):
    return next(b for b in entry.runtime_data.snapshot()["bridges"] if b["name"] == "bridge")["links"]


def last_list(mqtt_mock):
    call = [c for c in mqtt_mock.async_publish.call_args_list if c.args[0] == f"{BRIDGE}/links"][-1]
    assert call.args[3] is True  # retained
    return call.args[1]


async def test_a_link_reaches_the_bridge(entry, set_link, mqtt_mock):
    assert await set_link("TOGGLE") is None
    text = f"{FORMAT}\n{BUTTON} {MARK} button {LAMP} light TOGGLE long press"
    assert last_list(mqtt_mock) == text
    assert dump("links", text) == text  # the bridge reads the same
    (link,) = shown(entry)
    assert link["works"] and link["command"] == "TOGGLE" and "key_mark" not in link

    # Another command takes its place, and none removes it
    assert await set_link("OFF") is None
    assert [k["command"] for k in shown(entry)] == ["OFF"]
    assert await set_link(None) is None
    assert last_list(mqtt_mock) == FORMAT
    assert shown(entry) == []


@pytest.mark.parametrize(
    ("command", "where"),
    [
        ("UNLOCK", {"control": "door"}),
        ("OPEN", {"control": "garage"}),
        ("STOP", {"control": "blind"}),
        ("BLINK", {}),
        ("ON", {"control": "nothing"}),
        ("ON", {"event_type": "short press"}),
        ("ON", {"event": "nothing"}),
        ("ON", {"target": "a30203040506"}),
    ],
)
async def test_what_a_link_can_not_do(set_link, mqtt_mock, command, where):
    mqtt_mock.async_publish.reset_mock()
    assert await set_link(command, **where) == "invalid_link"
    mqtt_mock.async_publish.assert_not_called()


async def test_the_limits_of_the_bridge(hass, set_link):
    assert await set_link("ON") is None
    assert await set_link("ON", control="relay") is None
    assert await set_link("OPEN", control="blind") == "too_many_links"
    assert await set_link("OFF") is None  # in the place of the first one
    await send(hass, f"{BRIDGE}/health", {"version": "0.9.0"})
    assert await set_link("ON") == "links_unsupported"


async def test_both_devices_need_the_same_bridge(hass, entry, set_link):
    assert await set_link("ON") is None
    await send(hass, "espnow2mqtt/garage/availability", "online")
    await describe(hass, LAMP, "Lamp", {"light": {"platform": "light"}}, bridge="garage")
    assert [k["works"] for k in shown(entry)] == [False]
    assert await set_link("ON") == "invalid_link"
    assert await set_link(None) is None
    assert shown(entry) == []


async def test_a_new_key_ends_the_links_of_a_button(hass, entry, set_link, mqtt_mock):
    assert await set_link("ON") is None
    await own(hass, BUTTON, OTHER_MARK)
    assert shown(entry) == []
    assert await set_link("ON") is None
    assert f"{BUTTON} {OTHER_MARK} " in last_list(mqtt_mock)


@pytest.mark.parametrize("gone", [BUTTON, LAMP])
async def test_a_forgotten_device_takes_its_links_along(hass, entry, set_link, mqtt_mock, gone):
    assert await set_link("ON") is None
    await send(hass, f"homeassistant/device/espnow2mqtt_{gone}/config", "")
    assert last_list(mqtt_mock) == FORMAT
    assert shown(entry) == []


async def test_the_broker_has_the_list(hass, entry):
    await send(hass, f"{BRIDGE}/links", f"{FORMAT}\n{BUTTON} {MARK} button {LAMP} light ON a b\n???")
    assert [k["event_type"] for k in shown(entry)] == ["a b"]
    assert not shown(entry)[0]["works"]  # the button has no such event
    for broken in ("e2m-links-2\nnews", "\xff", ""):
        await send(hass, f"{BRIDGE}/links", broken)
        assert shown(entry) == []


def test_the_page_offers_what_the_bridge_accepts():
    config = next(
        json.loads(line.split("\t")[2]) for line in dump().splitlines() if line.startswith("types\t")
    )
    commands = {key: commands_for(c) for key, c in config["components"].items()}
    offered = {key: known for key, known in commands.items() if known}
    assert sorted(offered) == sorted(dump("linkable").split())
    for key, known in offered.items():
        for command in known:
            assert command == "TOGGLE" or dump(key, command), f"the bridge refuses {key} {command}"
