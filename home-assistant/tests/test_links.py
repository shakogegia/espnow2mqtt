"""What devices control without Home Assistant: the list that the page makes for the bridge."""

import asyncio
import json
import os
import subprocess
from unittest.mock import patch
from zoneinfo import ZoneInfo

from homeassistant.exceptions import HomeAssistantError
import pytest
from pytest_homeassistant_custom_component.common import MockConfigEntry, async_fire_mqtt_message

from custom_components.espnow2mqtt import direct_control
from custom_components.espnow2mqtt.const import DOMAIN
from custom_components.espnow2mqtt.links import (
    CAN_DIM,
    FORMAT,
    commands_for,
    link_line,
    local_time,
    parse_link,
)

BUTTON, LAMP = "a10203040506", "a20203040506"
MARK, OTHER_MARK = "0123456789abcdef", "fedcba9876543210"
BRIDGE = "espnow2mqtt/bridge"
LINK = {
    "source": BUTTON, "trigger": "button", "when": "long press", "target": LAMP, "control": "light",
}  # fmt: skip


def dump(*args):
    return subprocess.run(
        [os.environ["DUMP_MESSAGES"], *args], capture_output=True, text=True
    ).stdout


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
    await send(hass, f"{BRIDGE}/health", {"max_links": 2, "links_version": 4})
    await describe(
        hass,
        BUTTON,
        "Button",
        {
            "button": {"platform": "event", "event_types": ["long press"]},
            "motion": {"platform": "binary_sensor", "device_class": "motion"},
            "humidity": {"platform": "sensor", "unit_of_measurement": "%"},
            "status": {"platform": "sensor"},
            "rssi": {
                "platform": "sensor",
                "unit_of_measurement": "dBm",
                "entity_category": "diagnostic",
            },
        },
    )
    await describe(
        hass,
        LAMP,
        "Lamp",
        {
            "light": {"platform": "light"},
            "dimmer": {"platform": "light", "brightness_template": "x"},
            "relay": {"platform": "switch"},
            "blind": {"platform": "cover", "payload_stop": None},
            "garage": {"platform": "cover", "device_class": "garage"},
            "door": {"platform": "lock"},
            "spot": {
                "platform": "light",
                "brightness_template": "x",
                "color_temp_template": "x",
                "min_mireds": 153,
                "max_mireds": 500,
                "red_template": "x",
            },
            "fan": {"platform": "fan", "percentage_command_topic": "x", "speed_range_max": 3},
            "shade": {"platform": "cover", "set_position_topic": "x"},
        },
    )
    await own(hass, BUTTON, MARK)
    await own(hass, LAMP, OTHER_MARK)
    return entry


@pytest.fixture
async def change_links(hass, entry, hass_ws_client):
    client = await hass_ws_client(hass)

    async def change_links(bridge="bridge", **lists):
        message = {"type": f"{DOMAIN}/change_links", "bridge": bridge, **lists}
        await client.send_json_auto_id(message)
        answer = await client.receive_json()
        return None if answer["success"] else answer["error"]["translation_key"]

    return change_links


@pytest.fixture
async def add(change_links):
    async def add(command, **fields):
        return await change_links(add=[{**LINK, **fields, "command": command}])

    return add


@pytest.fixture
async def remove(change_links):
    async def remove(command):
        return await change_links(remove=[{**LINK, "command": command}])

    return remove


def shown(entry):
    return next(b for b in entry.runtime_data.snapshot()["bridges"] if b["name"] == "bridge")[
        "links"
    ]


def last_list(mqtt_mock):
    call = [c for c in mqtt_mock.async_publish.call_args_list if c.args[0] == f"{BRIDGE}/links"][-1]
    assert call.args[3] is True  # retained
    return call.args[1]


async def test_a_link_reaches_the_bridge(entry, add, remove, mqtt_mock):
    assert await add("TOGGLE") is None
    text = f"{FORMAT}\n{BUTTON} {MARK} button {LAMP} light TOGGLE long press"
    assert last_list(mqtt_mock) == text
    assert dump("links", text) == text  # the bridge reads the same
    (link,) = shown(entry)
    assert link["works"] and link["command"] == "TOGGLE" and "key_mark" not in link

    # Another command takes its place
    assert await add("OFF") is None
    assert [k["command"] for k in shown(entry)] == ["OFF"]
    assert await remove("OFF") is None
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
        ("ON", {"when": "short press"}),
        ("ON", {"trigger": "nothing"}),
        ("ON", {"target": "a30203040506"}),
        ("ON", {"trigger": "motion", "when": "detected"}),
        ("ON", {"trigger": "humidity", "when": "on"}),
        ("ON", {"trigger": "humidity", "when": "above 60"}),
        ("ON", {"trigger": "humidity", "when": "above 60 61"}),
        ("ON", {"trigger": "humidity", "when": "below 60 59"}),
        ("ON", {"trigger": "humidity", "when": "above 60 57\n"}),
        ("ON", {"trigger": "status", "when": "above 60 57"}),
        ("ON", {"trigger": "rssi", "when": "above -60 -65"}),
        ("TOGGLE+90000", {}),
        ("NEXT", {}),
        ("NEXT", {"control": "garage"}),
        ("NEXT+60", {"control": "blind"}),
        ("BRIGHTER", {}),
        ("ON,brightness=20", {}),
        ("ON,brightness=0", {"control": "dimmer"}),
        ("ON,brightness=256", {"control": "dimmer"}),
        ("OFF,brightness=20", {"control": "dimmer"}),
        ("DARKER+60", {"control": "dimmer"}),
        ("ON,speed=4", {"control": "fan"}),
        ("ON,speed=0", {"control": "fan"}),
        ("speed=2", {"control": "fan"}),
        ("OFF,speed=2", {"control": "fan"}),
        ("ON,speed=2", {"control": "relay"}),
        ("position=101", {"control": "shade"}),
        ("position=40+60", {"control": "shade"}),
        ("OPEN,position=40", {"control": "shade"}),
        ("position=40", {"control": "blind"}),
        ("position=40", {"control": "garage"}),
        ("ON,color_temp=152", {"control": "spot"}),
        ("ON,color_temp=501", {"control": "spot"}),
        ("ON,color=ff80", {"control": "spot"}),
        ("ON,color=FF8000", {"control": "spot"}),
        ("ON,color=ff8000,color_temp=300", {"control": "spot"}),
        ("ON,brightness=51,brightness=52", {"control": "spot"}),
        ("ON,brightness=000051", {"control": "spot"}),
        ("ON,color=ff8000", {"control": "dimmer"}),
        ("ON,effect=1", {"control": "spot"}),
        ("ON,", {"control": "spot"}),
        ("ON+", {}),
        ("ON+90000", {}),
    ],
)
async def test_what_a_link_can_not_do(add, mqtt_mock, command, where):
    mqtt_mock.async_publish.reset_mock()
    assert await add(command, **where) == "invalid_link"
    mqtt_mock.async_publish.assert_not_called()


@pytest.mark.parametrize(
    ("command", "control"),
    [
        ("ON,speed=2", "fan"),
        ("ON,speed=3+600", "fan"),
        ("position=0", "shade"),
        ("position=40", "shade"),
        ("ON,color_temp=153", "spot"),
        ("ON,brightness=51,color_temp=370+60", "spot"),
        ("ON,color=ff8000", "spot"),
        ("ON,color_temp=500,brightness=255", "spot"),
        ("ON,color=123456", "spot"),
    ],
)
async def test_a_link_sets_a_speed_a_position_and_a_color(entry, add, mqtt_mock, command, control):
    assert await add(command, control=control) is None
    text = last_list(mqtt_mock)
    assert text.endswith(f" {control} {command} long press")
    assert dump("links", text) == text  # the bridge reads the same
    assert shown(entry)[0]["works"]


async def test_the_page_learns_what_a_control_can_be_set_to(entry):
    (lamp,) = (d for d in entry.runtime_data.snapshot()["devices"] if d["mac"] == LAMP)
    values = {e["key"]: e["values"] for e in lamp["entities"]}
    assert values == {
        "light": {},
        "dimmer": {"brightness": [1, 255]},
        "relay": {},
        "blind": {},
        "garage": {},
        "door": {},
        "spot": {"brightness": [1, 255], "color_temp": [153, 500], "color": [0, 0xFFFFFF]},
        "fan": {"speed": [1, 3]},
        "shade": {"position": [0, 100]},
    }


async def test_the_limits_of_the_bridge(hass, add):
    assert await add("ON") is None
    assert await add("ON", control="relay") is None
    assert await add("OPEN", control="blind") == "too_many_links"
    assert await add("OFF") is None  # in the place of the first one
    await send(hass, f"{BRIDGE}/health", {"version": "0.9.0"})
    assert await add("ON") == "links_unsupported"


@pytest.mark.parametrize(
    ("command", "fields"),
    [
        ("ON+300", {}),
        ("BRIGHTER", {"control": "dimmer"}),
        ("ON,brightness=255+60", {"control": "dimmer"}),
        ("ON+0", {"trigger": "motion", "when": "on"}),
        ("TOGGLE", {"trigger": "motion", "when": "off"}),
        ("OPEN+0", {"trigger": "humidity", "when": "above 60.5 57", "control": "blind"}),
        ("OFF+60", {"trigger": "humidity", "when": "below -5 -4.5"}),
    ],
)
async def test_sensors_and_ends_need_a_newer_bridge(hass, entry, add, mqtt_mock, command, fields):
    assert await add(command, **fields) is None
    text = last_list(mqtt_mock)
    assert dump("links", text) == text
    assert shown(entry)[0]["works"]
    async_fire_mqtt_message(hass, f"{BRIDGE}/health", json.dumps({"max_links": 2}))
    await hass.async_block_till_done()
    assert await add(command, **fields) == "links_unsupported"


@pytest.mark.parametrize(("command", "control"), [("TOGGLE+300", "light"), ("NEXT", "blind")])
async def test_one_button_needs_the_newest_bridge(hass, entry, add, mqtt_mock, command, control):
    assert await add(command, control=control) is None
    text = last_list(mqtt_mock)
    assert dump("links", text) == text
    assert shown(entry)[0]["works"]
    await send(hass, f"{BRIDGE}/health", {"max_links": 2, "links_version": 2})
    assert await add(command, control=control) == "links_unsupported"
    # What that bridge can do still goes
    assert await add("ON+300", control=control if control == "light" else "relay") is None


async def test_a_change_takes_the_place_of_the_old_one(entry, add, change_links, mqtt_mock):
    assert await add("ON") is None
    assert await add("ON", control="relay") is None
    old, new = {**LINK, "command": "ON"}, {**LINK, "when": "on", "trigger": "motion"}
    mqtt_mock.async_publish.reset_mock()
    # The bridge has no room for a third one
    assert await change_links(add=[{**new, "command": "ON+60"}]) == "too_many_links"
    assert await change_links(remove=[old], add=[{**new, "command": "ON+60"}]) is None
    assert mqtt_mock.async_publish.call_count == 1
    assert [k["command"] for k in shown(entry)] == ["ON", "ON+60"]
    # One that can't be changed stays
    assert await change_links(remove=[{**new, "command": "ON+60"}], add=[{**old, "when": "x"}])
    assert len(shown(entry)) == 2
    assert await change_links(bridge="nothing") == "unknown_bridge"


async def test_a_link_can_be_off_for_a_while(entry, add, change_links, mqtt_mock, hass_storage):
    assert await add("ON") is None
    link = {**LINK, "command": "ON"}
    # The bridge no longer has it, but the page still does
    assert await change_links(remove=[link], add=[link], paused=True) is None
    assert last_list(mqtt_mock) == FORMAT
    assert [(k["command"], k["paused"], k["works"]) for k in shown(entry)] == [("ON", True, True)]
    line = f"{BUTTON} {MARK} button {LAMP} light ON long press"
    assert hass_storage[f"{DOMAIN}.paused_links"]["data"] == {"bridge": f"{FORMAT}\n{line}"}

    # It needs no room in the bridge, which has room for two
    assert await add("ON", control="relay") is None
    assert await add("ON", control="dimmer") is None
    assert [k["paused"] for k in shown(entry)] == [False, False, True]
    assert await change_links(remove=[link], add=[link]) == "too_many_links"
    assert [k["paused"] for k in shown(entry)] == [False, False, True]
    assert await change_links(remove=[link, {**link, "control": "relay"}], add=[link]) is None
    assert [(k["control"], k["paused"]) for k in shown(entry)] == [
        ("dimmer", False),
        ("light", False),
    ]
    assert line in last_list(mqtt_mock)
    assert hass_storage[f"{DOMAIN}.paused_links"]["data"] == {}


async def test_one_place_has_one_link_also_if_it_is_off(entry, add, change_links, mqtt_mock):
    on, off = {**LINK, "command": "ON"}, {**LINK, "command": "OFF"}
    assert await change_links(add=[on], paused=True) is None
    assert last_list(mqtt_mock) == FORMAT
    # Another one for the same press and the same light takes its place, and the other way round
    assert await change_links(add=[off]) is None
    assert [(k["command"], k["paused"]) for k in shown(entry)] == [("OFF", False)]
    assert await change_links(add=[on], paused=True) is None
    assert [(k["command"], k["paused"]) for k in shown(entry)] == [("ON", True)]
    assert last_list(mqtt_mock) == FORMAT
    # What can't work is not kept either
    assert await change_links(add=[{**on, "control": "door"}], paused=True) == "invalid_link"
    assert await change_links(remove=[on]) is None
    assert shown(entry) == []


async def test_two_can_be_turned_off_at_once(hass, entry, add):
    links = [{**LINK, "control": control, "command": "ON"} for control in ("light", "dimmer")]
    for link in links:
        assert await add("ON", control=link["control"]) is None
    hub = entry.runtime_data
    save = hub.direct._paused_store.async_save

    async def slow(data):
        await asyncio.sleep(0.01)
        await save(data)

    with patch.object(hub.direct._paused_store, "async_save", slow):
        await asyncio.gather(
            *(hub.direct.async_change("bridge", [link], [link], paused=True) for link in links)
        )
    assert {k["control"]: k["paused"] for k in shown(entry)} == {"light": True, "dimmer": True}


async def test_an_older_list_from_the_broker_changes_nothing(hass, entry, add, mqtt_mock):
    assert await add("ON") is None  # the mock returns the first one by itself
    lists = []
    for command in ("ON", "OFF", "TOGGLE"):
        assert await add(command, control="dimmer") is None
        lists.append(last_list(mqtt_mock))
    now = shown(entry)
    # The broker returns each one, and the first two only after the last change
    for text in lists:
        await send(hass, "espnow2mqtt/bridge/links", text)
        assert shown(entry) == now
    # A change of somebody else counts, also if it is the same as an earlier one
    await send(hass, "espnow2mqtt/bridge/links", lists[0])
    assert [k["command"] for k in shown(entry)] == ["ON", "ON"]


async def test_nothing_is_lost_if_the_broker_fails(hass, entry, add, mqtt_mock, hass_storage):
    assert await add("ON") is None
    link = {**LINK, "command": "ON"}
    line = f"{BUTTON} {MARK} button {LAMP} light ON long press"
    hub, saved = entry.runtime_data, lambda: hass_storage[f"{DOMAIN}.paused_links"]["data"]
    state = lambda: [(k["command"], k["paused"]) for k in shown(entry)]  # noqa: E731

    # Turning it off: the bridge still runs it, and the page says so
    mqtt_mock.async_publish.side_effect = HomeAssistantError("The broker doesn't answer")
    with pytest.raises(HomeAssistantError):
        await hub.direct.async_change("bridge", [link], [link], paused=True)
    assert state() == [("ON", False)]
    # The same again works, and is still there after a restart
    mqtt_mock.async_publish.side_effect = None
    await hub.direct.async_change("bridge", [link], [link], paused=True)
    assert state() == [("ON", True)]
    assert last_list(mqtt_mock) == FORMAT
    assert saved() == {"bridge": f"{FORMAT}\n{line}"}

    # Turning it on: it stays off, here and in the file
    mqtt_mock.async_publish.side_effect = HomeAssistantError("The broker doesn't answer")
    with pytest.raises(HomeAssistantError):
        await hub.direct.async_change("bridge", [link], [link])
    assert state() == [("ON", True)]
    assert saved() == {"bridge": f"{FORMAT}\n{line}"}
    mqtt_mock.async_publish.side_effect = None
    await hub.direct.async_change("bridge", [link], [link])
    assert state() == [("ON", False)]
    assert line in last_list(mqtt_mock)
    assert saved() == {}


async def test_what_the_bridge_runs_is_not_off(hass, entry, add, change_links, hass_storage):
    link = {**LINK, "command": "ON"}
    assert await change_links(add=[link], paused=True) is None
    # Somebody else writes the list of the bridge
    line = f"{BUTTON} {MARK} button {LAMP} light OFF long press"
    await send(hass, f"{BRIDGE}/links", f"{FORMAT}\n{line}")
    assert [(k["command"], k["paused"]) for k in shown(entry)] == [("OFF", False)]
    # The next change forgets the one that nobody sees
    assert await add("ON", control="relay") is None
    assert hass_storage[f"{DOMAIN}.paused_links"]["data"] == {}


async def test_what_is_off_stays_off_after_a_restart(hass, entry, change_links, mqtt_mock):
    assert await change_links(add=[{**LINK, "command": "ON"}], paused=True) is None
    assert await hass.config_entries.async_reload(entry.entry_id)
    await send(hass, f"{BRIDGE}/availability", "online")
    for mac, mark in ((BUTTON, MARK), (LAMP, OTHER_MARK)):
        components = {"button": {"platform": "event", "event_types": ["long press"]}}
        await describe(hass, mac, "Again", {**components, "light": {"platform": "light"}})
        await own(hass, mac, mark)
    assert [(k["paused"], k["works"]) for k in shown(entry)] == [(True, True)]
    # The key of its button can change meanwhile
    await own(hass, BUTTON, OTHER_MARK)
    assert [(k["paused"], k["new_key"]) for k in shown(entry)] == [(True, True)]


async def test_the_page_knows_what_can_start_a_link(entry):
    device = next(d for d in entry.runtime_data.snapshot()["devices"] if d["mac"] == BUTTON)
    assert {e["key"]: e["trigger"] for e in device["entities"]} == {
        "button": "event", "motion": "state", "humidity": "value", "status": None, "rssi": None,
    }  # fmt: skip


async def test_both_devices_need_the_same_bridge(hass, entry, add, remove):
    assert await add("ON") is None
    await send(hass, "espnow2mqtt/garage/availability", "online")
    await describe(hass, LAMP, "Lamp", {"light": {"platform": "light"}}, bridge="garage")
    assert [k["works"] for k in shown(entry)] == [False]
    assert await add("ON") == "invalid_link"
    assert await remove("ON") is None
    assert shown(entry) == []


async def test_a_new_key_ends_the_links_of_a_button(hass, entry, add, change_links, mqtt_mock):
    assert await add("ON") is None
    assert not shown(entry)[0]["new_key"]
    await own(hass, BUTTON, OTHER_MARK)
    assert [(k["new_key"], k["works"]) for k in shown(entry)] == [(True, False)]
    # Somebody says that it is still the same button
    link = {**LINK, "command": "ON"}
    assert await change_links(remove=[link], add=[link]) is None
    assert (
        last_list(mqtt_mock) == f"{FORMAT}\n{BUTTON} {OTHER_MARK} button {LAMP} light ON long press"
    )
    assert [(k["new_key"], k["works"]) for k in shown(entry)] == [(False, True)]


@pytest.mark.parametrize("gone", [BUTTON, LAMP])
async def test_links_wait_for_a_forgotten_device(hass, entry, add, mqtt_mock, gone):
    assert await add("ON") is None
    mqtt_mock.async_publish.reset_mock()
    await send(hass, f"homeassistant/device/espnow2mqtt_{gone}/config", "")
    assert shown(entry) == []
    assert not [c for c in mqtt_mock.async_publish.call_args_list if c.args[0] == f"{BRIDGE}/links"]
    await describe(hass, gone, "Again", {"light": {"platform": "light"}})
    assert len(shown(entry)) == 1


async def test_links_of_forgotten_devices_make_room(hass, entry, add, mqtt_mock):
    gone = f"a30203040506 {MARK} button {LAMP} light ON press"
    await send(hass, f"{BRIDGE}/links", f"{FORMAT}\n{gone}")
    assert await add("ON") is None
    assert gone in last_list(mqtt_mock)
    assert await add("ON", control="relay") is None  # the bridge has room for two
    assert gone not in last_list(mqtt_mock)
    assert len(shown(entry)) == 2


async def test_the_broker_has_the_list(hass, entry):
    await send(
        hass, f"{BRIDGE}/links", f"{FORMAT}\n{BUTTON} {MARK} button {LAMP} light ON a b\n???"
    )
    assert [k["when"] for k in shown(entry)] == ["a b"]
    assert not shown(entry)[0]["works"]  # the button has no such event
    for broken in ("e2m-links-2\nnews", "\xff", ""):
        await send(hass, f"{BRIDGE}/links", broken)
        assert shown(entry) == []


def test_the_page_offers_what_the_bridge_accepts():
    config = next(
        json.loads(line.split("\t")[2])
        for line in dump().splitlines()
        if line.startswith("types\t")
    )
    commands = {key: commands_for(c) for key, c in config["components"].items()}
    offered = {key: known for key, known in commands.items() if known}
    assert sorted(offered) == sorted(dump("linkable").split())
    for key, known in offered.items():
        for command in known:
            depends = command in ("TOGGLE", "NEXT", *CAN_DIM)
            assert depends or dump(key, command), f"the bridge refuses {key} {command}"


# What the bridge says about a link, and a try from the page

LINE = f"{BUTTON} {MARK} button {LAMP} light ON+300 long press"


@pytest.fixture
async def start_try(hass, entry, hass_ws_client, mqtt_mock):
    """Ask the bridge to run links now. The answer comes when the bridge has said what it did."""
    client = await hass_ws_client(hass)

    async def start_try(*links):
        before = mqtt_mock.async_publish.call_count
        message = {"type": f"{DOMAIN}/try_links", "bridge": "bridge", "links": list(links)}
        await client.send_json_auto_id(message)
        for _ in range(100):
            if mqtt_mock.async_publish.call_count >= before + len(links):
                break
            await asyncio.sleep(0.01)

        async def answer():
            got = await client.receive_json()
            return got["result"]["results"] if got["success"] else got["error"]["translation_key"]

        return answer

    return start_try


def activity(entry):
    return [a for a in entry.runtime_data.snapshot()["activity"] if a["type"] == "link_failed"]


async def test_the_page_tries_a_link(hass, entry, add, start_try, mqtt_mock):
    assert await add("ON+300") is None
    assert await add("ON", control="relay") is None
    assert [link["last"] for link in shown(entry)] == [None, None]
    answer = await start_try(
        {**LINK, "command": "ON+300"}, {**LINK, "command": "ON", "control": "relay"}
    )
    sent = [c.args for c in mqtt_mock.async_publish.call_args_list[-2:]]
    other = f"{BUTTON} {MARK} button {LAMP} relay ON long press"
    assert sent == [
        (f"{BRIDGE}/set/try_link", LINE, 1, False),
        (f"{BRIDGE}/set/try_link", other, 1, False),
    ]
    await send(hass, f"{BRIDGE}/link_result", f"waits {other}")
    await send(hass, f"{BRIDGE}/link_result", f"ran {LINE}")
    assert await answer() == ["ran", "waits"]
    assert [link["last"]["result"] for link in shown(entry)] == ["ran", "waits"]


async def test_a_bridge_that_says_nothing_about_a_try(hass, entry, add, start_try, monkeypatch):
    monkeypatch.setattr(direct_control, "TRY_TIMEOUT", 0.05)
    assert await add("ON+300") is None
    answer = await start_try({**LINK, "command": "ON+300"})
    assert await answer() == ["no_answer"]
    assert shown(entry)[0]["last"] is None
    # What it says later is still what it did
    await send(hass, f"{BRIDGE}/link_result", f"ran {LINE}")
    assert shown(entry)[0]["last"]["result"] == "ran"


async def test_only_what_the_bridge_runs_can_be_tried(hass, entry, add, change_links, start_try):
    assert await add("ON+300") is None
    assert await (await start_try({**LINK, "command": "OFF"}))() == "unknown_link"
    # Not what is turned off
    assert await change_links(add=[{**LINK, "command": "ON+300"}], paused=True) is None
    assert await (await start_try({**LINK, "command": "ON+300"}))() == "unknown_link"
    # An older bridge would not answer
    assert await add("ON+300") is None
    await send(hass, f"{BRIDGE}/health", {"max_links": 2, "links_version": 3})
    assert await (await start_try({**LINK, "command": "ON+300"}))() == "links_unsupported"


async def test_the_page_learns_what_a_link_did(hass, entry, add, remove):
    assert await add("ON+300") is None
    await send(hass, f"{BRIDGE}/links", f"{FORMAT}\n{LINE}")
    await send(hass, f"{BRIDGE}/link_result", f"ran {LINE}")
    (link,) = shown(entry)
    assert link["last"]["result"] == "ran" and link["last"]["at"]
    await send(hass, f"{BRIDGE}/link_result", f"back {LINE}")
    assert shown(entry)[0]["last"]["result"] == "back"
    assert activity(entry) == []

    # Why it did nothing, once and not after every motion
    for _ in range(3):
        await send(hass, f"{BRIDGE}/link_result", f"UnknownDevice {LINE}")
    assert shown(entry)[0]["last"]["result"] == "UnknownDevice"
    (failed,) = activity(entry)
    assert (failed["mac"], failed["name"], failed["detail"]) == (LAMP, "Lamp", "light")
    assert (failed["message"], failed["bridge"]) == ("UnknownDevice", "bridge")
    await send(hass, f"{BRIDGE}/link_result", f"ran {LINE}")
    await send(hass, f"{BRIDGE}/link_result", f"waits {LINE}")
    assert [a["message"] for a in activity(entry)] == ["UnknownDevice", "waits"]

    # Not what it can't read, what is old, and what it doesn't run
    for payload in ("ran", f"ran  {LINE}", f"{LINE}", f"ran {LINE} ".replace("ON+300", "OFF")):
        await send(hass, f"{BRIDGE}/link_result", payload)
    async_fire_mqtt_message(hass, f"{BRIDGE}/link_result", f"Unsupported {LINE}", retain=True)
    await send(hass, "espnow2mqtt/other/link_result", f"Unsupported {LINE}")
    assert shown(entry)[0]["last"]["result"] == "waits"
    assert len(activity(entry)) == 2

    # A link that comes back starts with nothing
    await send(hass, f"{BRIDGE}/links", FORMAT)
    await send(hass, f"{BRIDGE}/links", f"{FORMAT}\n{LINE}")
    assert shown(entry)[0]["last"] is None


# Only if

WINDOW = "a30203040506"
DARK = f"{WINDOW} lux below 40"


@pytest.fixture
async def window(hass, entry):
    """Add a third device, with what a condition can look at."""
    await send(hass, f"{BRIDGE}/health", {"max_links": 4, "links_version": 5})
    components = {
        "lux": {"platform": "sensor", "unit_of_measurement": "lx"},
        "open": {"platform": "binary_sensor"},
        "guests": {"platform": "switch", "entity_category": "config"},
        "rssi": {
            "platform": "sensor",
            "unit_of_measurement": "dBm",
            "entity_category": "diagnostic",
        },
        "text": {"platform": "sensor"},
        "door": {"platform": "lock"},
    }
    await describe(hass, WINDOW, "Window", components)
    await own(hass, WINDOW, OTHER_MARK)


async def test_a_link_with_a_condition_reaches_the_bridge(
    entry, add, change_links, mqtt_mock, window
):
    assert await add("ON+300", only_if=DARK) is None
    line = f"{BUTTON} {MARK} button {LAMP} light ON+300 long press | if {DARK}"
    assert last_list(mqtt_mock) == f"{FORMAT}\n{line}"
    # The bridge reads the same
    assert dump("links", last_list(mqtt_mock)) == last_list(mqtt_mock)
    (link,) = shown(entry)
    assert (link["when"], link["only_if"], link["works"]) == ("long press", DARK, True)
    # The one without it is another one
    assert await change_links(remove=[{**LINK, "command": "ON+300"}]) is None
    assert len(shown(entry)) == 1
    assert await change_links(remove=[{**LINK, "command": "ON+300", "only_if": DARK}]) is None
    assert shown(entry) == []


@pytest.mark.parametrize(
    "only_if",
    [f"{WINDOW} open on", f"{WINDOW} guests off", f"{LAMP} light on", f"{WINDOW} lux above -1.5"],
)
async def test_what_a_condition_can_look_at(add, window, only_if):
    assert await add("ON", only_if=only_if) is None


@pytest.mark.parametrize(
    "only_if",
    [
        "away",
        "time 22:00 22:00",
        "time 24:00 06:00",
        f"{WINDOW} lux on",
        f"{WINDOW} open below 1",
        f"{WINDOW} rssi below 1",
        f"{WINDOW} text on",
        f"{WINDOW} door on",
        f"{WINDOW} nothing on",
        f"{WINDOW} lux below 40\n",
        f"{WINDOW} lux below nan",
        "a90203040506 lux below 40",
    ],
)
async def test_what_a_condition_can_not_look_at(entry, add, window, only_if):
    assert await add("ON", only_if=only_if) == "invalid_link"
    assert shown(entry) == []


async def test_a_condition_needs_the_newest_bridge(hass, entry, add, window):
    await send(hass, f"{BRIDGE}/health", {"max_links": 4, "links_version": 4})
    assert await add("ON", only_if="time 22:00 06:00") == "links_unsupported"
    assert await add("ON") is None


async def test_links_with_other_conditions_share_a_place(entry, add, window):
    dim, bright = "time 22:00 06:00", "time 06:00 22:00"
    assert await add("ON", only_if=dim) is None
    assert await add("OFF", only_if=bright) is None
    assert await add("TOGGLE", only_if=dim) is None
    assert [(k["command"], k["only_if"]) for k in shown(entry)] == [
        ("OFF", bright),
        ("TOGGLE", dim),
    ]
    # One that always runs would run with each of them
    assert await add("ON") is None
    assert [(k["command"], k["only_if"]) for k in shown(entry)] == [("ON", "")]
    assert await add("ON", only_if=dim) is None
    assert [k["only_if"] for k in shown(entry)] == [dim]


async def test_a_link_without_what_it_looks_at(hass, entry, add, window):
    assert await add("ON", only_if=DARK) is None
    assert [k["works"] for k in shown(entry)] == [True]
    # The bridge no longer runs it, so the page has to show it
    await send(hass, f"homeassistant/device/espnow2mqtt_{WINDOW}/config", "")
    assert [k["works"] for k in shown(entry)] == [False]


async def test_a_new_sensor_takes_the_place_of_the_old_one(hass, entry, add, window):
    new = "a40203040506"
    assert await add("ON", only_if=DARK) is None
    await describe(hass, new, "New", {"lux": {"platform": "sensor", "unit_of_measurement": "lx"}})
    await own(hass, new, MARK)
    await entry.runtime_data.direct.async_move(WINDOW, new)
    assert [(k["only_if"], k["works"]) for k in shown(entry)] == [(f"{new} lux below 40", True)]


async def test_a_condition_that_is_not_true_is_no_failure(hass, entry, add, window):
    assert await add("ON+300", only_if=DARK) is None
    line = f"{LINE} | if {DARK}"
    await send(hass, f"{BRIDGE}/link_result", f"unmet {line}")
    assert shown(entry)[0]["last"]["result"] == "unmet"
    assert activity(entry) == []
    await send(hass, f"{BRIDGE}/link_result", f"unchecked {line}")
    assert [a["message"] for a in activity(entry)] == ["unchecked"]


async def test_a_long_list_fits_through_a_cable(hass, entry, add, window):
    await send(hass, f"{BRIDGE}/health", {"max_links": 64, "links_version": 5})
    key = "k" * 1000
    await describe(hass, WINDOW, "Window", {key: {"platform": "binary_sensor"}})
    results = [
        await add("ON", only_if=f"{WINDOW} {key} {is_on}", control=control)
        for control in ("light", "dimmer", "relay", "spot")
        for is_on in ("on", "off")
    ]
    assert results == [None] * 7 + ["too_many_links"]
    assert len(shown(entry)) == 7


@pytest.mark.parametrize(
    "when", ["single", "a | b", "single | if away", "x | if y", f"single | if {DARK} and more"]
)
def test_an_unknown_condition_is_a_part_of_what_starts_a_link(when):
    for only_if in ("", DARK):
        line = f"{BUTTON} {MARK} button {LAMP} light ON {when}" + (
            f" | if {only_if}" if only_if else ""
        )
        link = parse_link(line)
        assert (link.when, link.only_if, link_line(link)) == (when, only_if, line)
        assert dump("links", f"{FORMAT}\n{line}") == f"{FORMAT}\n{line}"


@pytest.mark.parametrize(
    ("zone", "text"),
    [
        ("Europe/Amsterdam", "3600 1806195600 7200"),
        ("America/Los_Angeles", "-28800 1805018400 -25200"),
        ("Australia/Lord_Howe", "39600 1806764400 37800"),
        ("Asia/Tbilisi", "14400"),
    ],
)
async def test_the_clock_on_the_wall(hass, entry, mqtt_mock, freezer, zone, text):
    now = 1798183801
    assert local_time(now, ZoneInfo(zone)) == text
    freezer.move_to("2026-12-25T07:30:01Z")
    await hass.config.async_set_time_zone(zone)
    for version, sent in ((4, f"{now}"), (5, f"{now} {text}")):
        await send(hass, f"{BRIDGE}/health", {"max_links": 4, "links_version": version})
        assert mqtt_mock.async_publish.call_args.args[:2] == (f"{BRIDGE}/set/time", sent)
