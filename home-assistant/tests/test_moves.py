"""A device that moves to another bridge without a new pairing."""

import asyncio

from homeassistant.helpers import entity_registry as er
import pytest
from pytest_homeassistant_custom_component.common import async_fire_mqtt_message

from custom_components.espnow2mqtt import hub as hub_module
from custom_components.espnow2mqtt.links import parse_links

# pytest finds the fixtures of the other files by their names here
from test_links import (  # noqa: F401
    BRIDGE,
    BUTTON,
    LAMP,
    LINK,
    describe,
    entry,
    own,
    send,
)
from test_replaced_device import devices, ws  # noqa: F401

GARAGE = "espnow2mqtt/garage"
CAN_MOVE = {"max_links": 2, "links_version": 4, "connections": True, "moves": True}
PARTS = {
    BUTTON: ("Button", {"button": {"platform": "event", "event_types": ["long press"]}}),
    LAMP: ("Lamp", {"light": {"platform": "light"}, "relay": {"platform": "switch"}}),
}


@pytest.fixture
async def two(hass, entry, mqtt_mock):
    """Two bridges that can move devices, and what the first one answers."""
    await send(hass, f"{GARAGE}/availability", "online")
    for bridge in (BRIDGE, GARAGE):
        await send(hass, f"{bridge}/health", CAN_MOVE)
    for mac in PARTS:
        await arrives(hass, mac, "bridge")
    answers = {"result": "moved"}

    async def on_publish(topic, payload, *_, **__):
        if not topic.endswith("set/e2m_move") or (result := answers["result"]) is None:
            return
        mac = topic.split("/")[1]
        if result == "moved":
            hass.async_create_task(arrives(hass, mac, payload))
        async_fire_mqtt_message(hass, f"{BRIDGE}/move_result", f"{mac} {payload} {result}")

    mqtt_mock.async_publish.side_effect = on_publish
    return answers


async def arrives(hass, mac, bridge):
    await describe(hass, mac, *PARTS[mac], bridge=bridge)


def activity(entry, kind):
    entries = entry.runtime_data.snapshot()["activity"]
    return [(e["mac"], e["bridge"]) for e in entries if e["type"] == kind]


def links_of(entry, name):
    bridges = {b["name"]: b for b in entry.runtime_data.snapshot()["bridges"]}
    return [(link["command"], link["works"], link["paused"]) for link in bridges[name]["links"]]


def orders(mqtt_mock, part):
    return [
        (c.args[0], c.args[1])
        for c in mqtt_mock.async_publish.call_args_list
        if c.args[0].endswith(part)
    ]


async def test_a_device_moves_with_its_entities(hass, entry, two, ws, mqtt_mock):
    entity = er.async_get(hass).async_get_entity_id("event", "mqtt", "button")
    await send(hass, f"espnow2mqtt/{BUTTON}/diagnostics", {"rssi": -50, "route": "Bridge"})
    assert (await ws("move_device", mac=BUTTON, bridge="garage"))["success"]
    assert orders(mqtt_mock, "e2m_move") == [(f"espnow2mqtt/{BUTTON}/set/e2m_move", "garage")]
    moved = devices(entry)[BUTTON]
    assert (moved["bridge"], devices(entry)[LAMP]["bridge"]) == ("garage", "bridge")
    # How the old bridge heard it says nothing about the new one
    assert (moved["rssi"], moved["route"]) == (None, None)
    assert moved["last_seen"]
    assert er.async_get(hass).async_get_entity_id("event", "mqtt", "button") == entity
    assert activity(entry, "moved") == [(BUTTON, "garage")]
    # It is there already
    assert (await ws("move_device", mac=BUTTON, bridge="garage"))["success"]
    assert len(orders(mqtt_mock, "e2m_move")) == 1


async def test_a_device_that_goes_back_is_in_the_activity(hass, entry, two, ws):
    assert (await ws("move_device", mac=BUTTON, bridge="garage"))["success"]
    await arrives(hass, BUTTON, "bridge")
    assert devices(entry)[BUTTON]["bridge"] == "bridge"
    assert activity(entry, "moved_back") == [(BUTTON, "bridge")]
    # Somebody who pairs it with the old bridge gives it a new key
    assert (await ws("move_device", mac=BUTTON, bridge="garage"))["success"]
    await own(hass, BUTTON, "00112233445566aa")
    await arrives(hass, BUTTON, "bridge")
    assert len(activity(entry, "moved_back")) == 1
    assert len(activity(entry, "moved")) == 2


@pytest.mark.parametrize(
    ("result", "key"),
    [
        ("NoAnswer", "move_no_answer"),
        ("AuthFailed", "move_other_key"),
        ("NoBackupKey", "move_other_key"),
        ("TooManyDevices", "move_full"),
        ("Updating", "update_running"),
        ("Busy", "move_running"),
        ("UnreadableBackup", "move_unreadable_backup"),
        ("UnknownDevice", "move_elsewhere"),
        ("CryptoFailed", "move_failed"),
        (None, "move_unconfirmed"),
    ],
)
async def test_the_page_says_why_a_device_stays(entry, two, ws, monkeypatch, result, key):
    monkeypatch.setattr(hub_module, "MOVE_TIMEOUT", 0.05 if result is None else 5)
    two["result"] = result
    answer = await ws("move_device", mac=BUTTON, bridge="garage")
    assert answer["error"]["translation_key"] == key
    assert devices(entry)[BUTTON]["bridge"] == "bridge"
    assert activity(entry, "moved") == []
    # The next try can work
    two["result"] = "moved"
    assert (await ws("move_device", mac=BUTTON, bridge="garage"))["success"]


async def test_a_move_needs_two_bridges_that_can_do_it(hass, entry, two, ws, mqtt_mock):
    async def refused(mac=BUTTON, bridge="garage"):
        return (await ws("move_device", mac=mac, bridge=bridge))["error"]["translation_key"]

    assert await refused(bridge="attic") == "unknown_bridge"
    assert await refused(mac="a90203040506") == "unknown_device"
    for bridge in (BRIDGE, GARAGE):
        await send(hass, f"{bridge}/health", {"links_version": 4})
        assert await refused() == "move_unsupported"
        await send(hass, f"{bridge}/health", CAN_MOVE)
        await send(hass, f"{bridge}/availability", "offline")
        assert await refused() == "bridge_offline"
        await send(hass, f"{bridge}/availability", "online")
    assert orders(mqtt_mock, "e2m_move") == []


async def test_a_second_move_waits_for_the_first(hass, entry, two):
    two["result"] = None
    first = hass.async_create_background_task(
        entry.runtime_data.async_move_device(BUTTON, "garage"), "move"
    )
    await asyncio.sleep(0)
    with pytest.raises(hub_module.HomeAssistantError) as refused:
        await entry.runtime_data.async_move_device(BUTTON, "garage")
    assert refused.value.translation_key == "move_running"
    # An answer about something else ends nothing
    for text in (f"{LAMP} garage Busy", f"{BUTTON} attic Busy", BUTTON, ""):
        await send(hass, f"{BRIDGE}/move_result", text)
    async_fire_mqtt_message(hass, f"{BRIDGE}/move_result", f"{BUTTON} garage Busy", retain=True)
    await asyncio.sleep(0.01)
    assert not first.done()
    await arrives(hass, BUTTON, "garage")
    await first


async def test_the_old_bridge_forgets_how_the_device_reached_it(hass, entry, two, ws, mqtt_mock):
    await send(hass, f"{BRIDGE}/connections", f"{BUTTON}={LAMP} {LAMP}=direct")
    assert (await ws("move_device", mac=BUTTON, bridge="garage"))["success"]
    assert devices(entry)[BUTTON]["connection"] is None
    assert orders(mqtt_mock, "/connections") == [(f"{BRIDGE}/connections", f"{LAMP}=direct")]


async def test_direct_control_follows_when_both_devices_moved(hass, entry, two, ws, mqtt_mock):
    def published():
        return [
            (topic, [link.command for link in parse_links(text)])
            for topic, text in orders(mqtt_mock, "/links")
        ]

    for command, paused in (("TOGGLE", False), ("ON", True)):
        control = "relay" if paused else "light"
        link = {**LINK, "control": control, "command": command}
        assert (await ws("change_links", bridge="bridge", add=[link], paused=paused))["success"]
    mqtt_mock.async_publish.reset_mock()

    assert (await ws("move_device", mac=LAMP, bridge="garage"))["success"]
    await hass.async_block_till_done()
    # It waits at the old bridge, which has the button
    assert links_of(entry, "bridge") == [("TOGGLE", False, False), ("ON", False, True)]
    assert (links_of(entry, "garage"), published()) == ([], [])

    assert (await ws("move_device", mac=BUTTON, bridge="garage"))["success"]
    await hass.async_block_till_done()
    assert links_of(entry, "garage") == [("TOGGLE", True, False), ("ON", True, True)]
    assert links_of(entry, "bridge") == []
    assert published() == [(f"{GARAGE}/links", ["TOGGLE"]), (f"{BRIDGE}/links", [])]


async def test_direct_control_stays_if_the_new_bridge_can_not_do_it(hass, entry, two, ws):
    link = {**LINK, "command": "TOGGLE"}
    assert (await ws("change_links", bridge="bridge", add=[link]))["success"]
    await send(hass, f"{GARAGE}/health", {**CAN_MOVE, "max_links": 0})
    for mac in (LAMP, BUTTON):
        assert (await ws("move_device", mac=mac, bridge="garage"))["success"]
    await hass.async_block_till_done()
    assert links_of(entry, "garage") == []
    assert links_of(entry, "bridge") == [("TOGGLE", False, False)]


async def test_direct_control_does_not_follow_a_device_with_a_new_key(hass, entry, two, ws):
    link = {**LINK, "command": "TOGGLE"}
    assert (await ws("change_links", bridge="bridge", add=[link]))["success"]
    await own(hass, BUTTON, "00112233445566aa")
    for mac in (LAMP, BUTTON):
        await arrives(hass, mac, "garage")
    assert links_of(entry, "garage") == []
    assert activity(entry, "moved") == []
