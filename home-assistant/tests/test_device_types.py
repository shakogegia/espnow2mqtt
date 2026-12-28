"""Lights, covers and other device types, both ways between Home Assistant and the bridge."""

import logging
import os
from pathlib import Path
import re
import subprocess

from homeassistant.components import infrared
from homeassistant.components.sensor import DEVICE_CLASS_UNITS
from homeassistant.exceptions import ServiceNotSupported, ServiceValidationError
from homeassistant.helpers import device_registry as dr
from homeassistant.setup import async_setup_component
from infrared_protocols.commands.nec import NECCommand
import pytest
from pytest_homeassistant_custom_component.common import (
    async_capture_events,
    async_fire_mqtt_message,
)

DUMP = os.environ["DUMP_MESSAGES"]
ROOT = Path(__file__).resolve().parents[2]


def dump(*args):
    run = subprocess.run([DUMP, *args], capture_output=True, text=True)
    return [line.split("\t") for line in run.stdout.splitlines()]


@pytest.fixture(scope="session")
def messages():
    return dump()


class Device:
    """Carries out the commands of Home Assistant with the bridge's own code."""

    def __init__(self, hass, mqtt_mock, messages, caplog):
        self.hass, self.mqtt, self.messages, self.caplog = hass, mqtt_mock, messages, caplog

    async def send(self, name):
        for found, topic, payload in self.messages:
            if found == name:
                async_fire_mqtt_message(self.hass, topic, payload)
        await self.hass.async_block_till_done()
        self.check_log()

    def check_log(self):
        assert not [
            r.getMessage()
            for r in self.caplog.records
            if r.levelno >= logging.WARNING and ("mqtt" in r.name or "template" in r.name)
        ]

    async def call(self, action, entity_id, **data):
        """Runs an action. Returns the commands, after the device carried them out."""
        self.mqtt.async_publish.reset_mock()
        domain, name = action.split(".")
        await self.hass.services.async_call(
            domain, name, {"entity_id": entity_id, **data}, blocking=True
        )
        commands = []
        for published in self.mqtt.async_publish.call_args_list:
            topic, payload = published.args[:2]
            prefix, key = topic.rsplit("/", 1)
            assert prefix == "espnow2mqtt/a20203040506/set"
            commands.append(payload)
            states = dump(key, str(payload))
            assert states, f"the bridge refuses {key} {payload}"
            for _, state_topic, state in states:
                async_fire_mqtt_message(self.hass, state_topic, state)
        await self.hass.async_block_till_done()
        self.check_log()
        return commands

    def state(self, entity_id):
        return self.hass.states.get(entity_id).state

    def attributes(self, entity_id, *names):
        found = self.hass.states.get(entity_id).attributes
        return tuple(found.get(name) for name in names)


@pytest.fixture
async def device(hass, mqtt_mock, messages, caplog):
    device = Device(hass, mqtt_mock, messages, caplog)
    await device.send("bridge")
    await device.send("types")
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    await device.send("types_reachable")
    await device.send("types_state")
    return device


STATES = {
    "light.types_lamp": "on",
    "light.types_bulb": "off",
    "cover.types_blind": "closing",
    "cover.types_gate": "closed",
    "valve.types_tap": "open",
    "valve.types_hose": "open",
    "lock.types_door": "locked",
    "lock.types_bolt": "jammed",
    "fan.types_fan": "on",
    "fan.types_hood": "off",
    "climate.types_heating": "heat",
    "climate.types_ac": "heat_cool",
    "text.types_note": "hello",
    "siren.types_siren": "on",
    "siren.types_buzzer": "off",
    "humidifier.types_mist": "on",
    "humidifier.types_dryer": "off",
    "water_heater.types_boiler": "eco",
    "water_heater.types_kettle": "on",
    "date.types_changed": "2026-12-25",
    "time.types_alarm": "07:30:00",
    "datetime.types_next": "2026-12-25T07:30:00+00:00",
    "alarm_control_panel.types_house": "disarmed",
    "alarm_control_panel.types_shed": "armed_away",
    "vacuum.types_robot": "docked",
    "vacuum.types_sweeper": "error",
    "lawn_mower.types_mower": "mowing",
    "lawn_mower.types_goat": "returning",
}


async def test_every_type_shows_its_state(device):
    assert {entity: device.state(entity) for entity in STATES} == STATES
    assert device.attributes(
        "light.types_lamp", "brightness", "rgb_color", "effect", "color_mode"
    ) == (128, (255, 0, 0), "None", "hs")
    assert device.attributes("light.types_bulb", "supported_color_modes") == (["onoff"],)
    assert device.attributes("cover.types_blind", "current_position", "current_tilt_position") == (
        40,
        100,
    )
    assert device.attributes("valve.types_tap", "current_position") == (25,)
    assert device.attributes(
        "fan.types_fan", "percentage", "oscillating", "direction", "preset_mode"
    ) == (50, True, "reverse", None)
    assert device.attributes(
        "climate.types_heating",
        "hvac_action",
        "current_temperature",
        "current_humidity",
        "temperature",
        "preset_mode",
        "min_temp",
        "max_temp",
        "humidity",
    ) == ("heating", 19.4, 45, 21.5, "eco", 5, 30, 55)
    assert device.attributes(
        "climate.types_ac",
        "target_temp_low",
        "target_temp_high",
        "fan_mode",
        "swing_mode",
        "temperature",
    ) == (20, 25, "low", "off", None)
    assert device.attributes("siren.types_siren", "tone", "volume_level") == (
        "Doorbell, short",
        0.4,
    )
    assert device.attributes(
        "humidifier.types_mist",
        "action",
        "current_humidity",
        "humidity",
        "mode",
        "min_humidity",
        "max_humidity",
    ) == ("humidifying", 44, 50, "Quiet, slow", 35, 75)
    assert device.attributes(
        "humidifier.types_dryer", "device_class", "humidity", "available_modes"
    ) == ("dehumidifier", 60, None)


async def test_unknown_states_show_as_unknown(device):
    await device.send("types_unknown")
    for entity in STATES:
        if entity != "text.types_note":
            assert device.state(entity) == "unknown", entity


async def test_a_tag_scanner(hass, device):
    assert await async_setup_component(hass, "tag", {})
    scans = async_capture_events(hass, "tag_scanned")
    await device.send("types_scan")
    [reader] = [d for d in dr.async_get(hass).devices if d.name == "Types"]
    assert [scan.data for scan in scans] == [
        {"tag_id": '04-A2-"B3"', "name": None, "device_id": reader.id}
    ]


async def test_infrared(hass, device):
    await infrared.async_send_command(
        hass, "infrared.types_led", NECCommand(address=4, command=8, repeat_count=1)
    )
    [published] = device.mqtt.async_publish.call_args_list
    topic, signal = published.args[:2]
    assert topic == "espnow2mqtt/a20203040506/set/led"
    assert signal.startswith("38000,9000,-4500,562,-562,")
    assert signal.endswith(",9000,-2250,562")  # the repeat
    assert len(signal) < 400
    assert dump("led", signal) == []  # it has no state
    device.check_log()

    heard = []
    infrared.async_subscribe_receiver(hass, "infrared.types_eye", heard.append)
    await device.send("types_signal")
    assert [(signal.timings, signal.modulation) for signal in heard] == [([9000, -4500, 560], None)]
    assert device.attributes("infrared.types_eye", "device_class") == ("receiver",)


async def test_alarms(device):
    house, shed = "alarm_control_panel.types_house", "alarm_control_panel.types_shed"
    assert device.attributes(house, "code_format", "code_arm_required", "supported_features") == (
        "number",
        True,
        11,
    )
    assert device.attributes(shed, "code_format", "code_arm_required", "supported_features") == (
        None,
        False,
        2,
    )

    async def commands(action, entity_id, **data):
        device.mqtt.async_publish.reset_mock()
        name = f"alarm_{action}"
        await device.hass.services.async_call(
            "alarm_control_panel", name, {"entity_id": entity_id, **data}, blocking=True
        )
        return [published.args[1] for published in device.mqtt.async_publish.call_args_list]

    assert await commands("arm_away", house, code="0042") == ["ARM_AWAY 0042"]
    assert await commands("disarm", house, code="0042") == ["DISARM 0042"]
    assert await commands("trigger", house) == ["TRIGGER"]
    with pytest.raises(ServiceValidationError):
        await commands("arm_away", house)
    assert await commands("arm_away", shed) == ["ARM_AWAY"]
    assert await commands("disarm", shed) == ["DISARM"]
    # The device decides, so nothing changes until it reports
    assert device.state(house) == "disarmed"
    device.check_log()


async def test_a_message(device):
    data = {"message": "Rain at five.\nTake a coat: 5 °C", "title": "Weather"}
    device.mqtt.async_publish.reset_mock()
    await device.hass.services.async_call(
        "notify", "send_message", {"entity_id": "notify.types_display", **data}, blocking=True
    )
    [published] = device.mqtt.async_publish.call_args_list
    assert published.args[:2] == ("espnow2mqtt/a20203040506/set/display", data["message"])
    device.check_log()


async def test_presence_survives_the_bridge(hass, device):
    keys = "device_tracker.types_keys"
    topic = "espnow2mqtt/a20203040506/state/keys"
    assert device.state(keys) == "unavailable"  # until the bridge says the first word
    for payload, state in (("home", "home"), ("not_home", "not_home"), ("home", "home")):
        async_fire_mqtt_message(hass, topic, payload)
        await hass.async_block_till_done()
        assert device.state(keys) == state
    assert device.attributes(keys, "source_type") == ("router",)
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "offline")
    await hass.async_block_till_done()
    assert device.state("light.types_lamp") == "unavailable"
    assert device.state(keys) == "home"
    device.check_log()


async def test_a_light(device):
    lamp = "light.types_lamp"
    assert await device.call(
        "light.turn_on", lamp, brightness=50, rgb_color=[0, 0, 255], transition=1.5
    ) == ["ON,brightness=50,color=0000ff,transition=1.5"]
    assert device.attributes(lamp, "brightness", "rgb_color") == (50, (0, 0, 255))
    await device.call("light.turn_on", lamp, color_temp_kelvin=4000)
    assert device.attributes(lamp, "color_mode", "color_temp_kelvin") == ("color_temp", 4000)
    for kelvin in (2000, 6535):  # the ends of the range
        await device.call("light.turn_on", lamp, color_temp_kelvin=kelvin)
    await device.call("light.turn_on", lamp, effect="Rainbow, slow")
    assert device.attributes(lamp, "effect") == ("Rainbow, slow",)
    await device.call("light.turn_off", lamp, transition=2)
    assert device.state(lamp) == "off"
    assert await device.call("light.turn_on", "light.types_bulb") == ["ON"]
    assert device.state("light.types_bulb") == "on"


async def test_covers(device):
    blind = "cover.types_blind"
    await device.call("cover.set_cover_position", blind, position=0)
    assert (device.state(blind), device.attributes(blind, "current_position")) == ("closed", (0,))
    await device.call("cover.open_cover", blind)
    assert (device.state(blind), device.attributes(blind, "current_position")) == ("open", (100,))
    assert await device.call("cover.stop_cover", blind) == ["STOP"]
    await device.call("cover.set_cover_tilt_position", blind, tilt_position=30)
    assert device.attributes(blind, "current_tilt_position") == (30,)
    await device.call("cover.close_cover_tilt", blind)
    assert device.attributes(blind, "current_tilt_position") == (0,)
    await device.call("cover.open_cover", "cover.types_gate")
    assert device.state("cover.types_gate") == "open"
    features = device.attributes("cover.types_gate", "supported_features")[0]
    assert features == 3  # open and close, but no stop


async def test_valves(device):
    for valve in ("valve.types_tap", "valve.types_hose"):
        await device.call("valve.close_valve", valve)
        assert device.state(valve) == "closed"
        await device.call("valve.open_valve", valve)
        assert device.state(valve) == "open"
    await device.call("valve.set_valve_position", "valve.types_tap", position=60)
    assert device.attributes("valve.types_tap", "current_position") == (60,)
    assert await device.call("valve.stop_valve", "valve.types_tap") == ["STOP"]


async def test_locks(device):
    await device.call("lock.unlock", "lock.types_door")
    assert device.state("lock.types_door") == "unlocked"
    await device.call("lock.open", "lock.types_door")
    assert device.state("lock.types_door") == "open"
    await device.call("lock.lock", "lock.types_bolt")
    assert device.state("lock.types_bolt") == "locked"
    assert device.attributes("lock.types_bolt", "supported_features") == (0,)


async def test_fans(device):
    fan = "fan.types_fan"
    await device.call("fan.set_percentage", fan, percentage=75)
    assert device.attributes(fan, "percentage") == (75,)
    await device.call("fan.set_preset_mode", fan, preset_mode="auto")
    assert device.attributes(fan, "preset_mode") == ("auto",)
    await device.call("fan.oscillate", fan, oscillating=False)
    await device.call("fan.set_direction", fan, direction="forward")
    assert device.attributes(fan, "direction") == ("forward",)
    await device.call("fan.set_percentage", fan, percentage=0)
    assert device.state(fan) == "off"
    await device.call("fan.turn_on", fan, percentage=25)
    assert (device.state(fan), device.attributes(fan, "percentage")) == ("on", (25,))
    await device.call("fan.turn_on", "fan.types_hood")
    assert device.state("fan.types_hood") == "on"


async def test_thermostats(device):
    heating, ac = "climate.types_heating", "climate.types_ac"
    await device.call("climate.set_temperature", heating, temperature=18.5)
    assert device.attributes(heating, "temperature") == (18.5,)
    await device.call("climate.set_preset_mode", heating, preset_mode="none")
    assert device.attributes(heating, "preset_mode") == ("none",)
    assert await device.call("climate.set_humidity", heating, humidity=40) == ["humidity=40"]
    assert device.attributes(heating, "humidity") == (40,)
    await device.call("climate.set_hvac_mode", heating, hvac_mode="off")
    assert device.state(heating) == "off"
    await device.call("climate.turn_on", heating)
    assert device.state(heating) == "heat"
    commands = await device.call(
        "climate.set_temperature", ac, target_temp_low=19, target_temp_high=24
    )
    assert commands == ["temperature_low=19.0", "temperature_high=24.0"]
    await device.call("climate.set_fan_mode", ac, fan_mode="auto")
    assert device.attributes(ac, "fan_mode") == ("auto",)
    await device.call("climate.set_swing_mode", ac, swing_mode="both")
    assert device.attributes(ac, "swing_mode") == ("both",)


async def test_sirens(device):
    siren = "siren.types_siren"
    assert await device.call(
        "siren.turn_on", siren, tone="Doorbell, short", volume_level=0.29, duration=5
    ) == ["ON,volume=29,duration=5,tone=Doorbell, short"]
    assert device.attributes(siren, "tone", "volume_level") == ("Doorbell, short", 0.29)
    assert await device.call("siren.turn_off", siren) == ["OFF"]
    assert device.state(siren) == "off"
    assert await device.call("siren.turn_on", siren, tone="Fire") == ["ON,tone=Fire"]
    assert device.state(siren) == "on"
    assert await device.call("siren.turn_on", "siren.types_buzzer") == ["ON"]
    assert device.attributes("siren.types_buzzer", "supported_features", "available_tones") == (
        3,
        None,
    )


async def test_vacuums(device):
    robot = "vacuum.types_robot"
    assert device.attributes(robot, "fan_speed", "fan_speed_list") == (
        "quiet",
        ["quiet", "Turbo, loud"],
    )
    for action, command, state in (
        ("start", "START", "cleaning"),
        ("pause", "PAUSE", "paused"),
        ("stop", "STOP", "idle"),
        ("return_to_base", "DOCK", "returning"),
        ("locate", "LOCATE", "docked"),
        ("clean_spot", "CLEAN_SPOT", "cleaning"),
    ):
        assert await device.call(f"vacuum.{action}", robot) == [command]
        assert device.state(robot) == state
    assert await device.call("vacuum.set_fan_speed", robot, fan_speed="Turbo, loud") == [
        "Turbo, loud"
    ]
    assert device.attributes(robot, "fan_speed") == ("Turbo, loud",)


async def test_a_vacuum_offers_only_what_it_can(device):
    sweeper = "vacuum.types_sweeper"
    with pytest.raises(ServiceNotSupported):
        await device.call("vacuum.return_to_base", sweeper)
    assert await device.call("vacuum.start", sweeper) == ["START"]
    assert device.state(sweeper) == "cleaning"


async def test_lawn_mowers(device):
    mower = "lawn_mower.types_mower"
    assert await device.call("lawn_mower.pause", mower) == ["PAUSE"]
    assert device.state(mower) == "paused"
    assert await device.call("lawn_mower.dock", mower) == ["DOCK"]
    assert device.state(mower) == "returning"
    assert await device.call("lawn_mower.start_mowing", mower) == ["START"]
    assert device.state(mower) == "mowing"
    goat = "lawn_mower.types_goat"
    with pytest.raises(ServiceNotSupported):
        await device.call("lawn_mower.dock", goat)
    assert await device.call("lawn_mower.start_mowing", goat) == ["START"]


async def test_a_robot_that_knows_nothing_has_no_state(hass, device):
    for entity, state in (
        ("vacuum.types_robot", '{"state":null,"fan_speed":null}'),
        ("lawn_mower.types_mower", "{}"),
    ):
        key = entity.removeprefix("vacuum.types_").removeprefix("lawn_mower.types_")
        async_fire_mqtt_message(hass, f"espnow2mqtt/a20203040506/state/{key}", state)
        await hass.async_block_till_done()
        assert device.state(entity) == "unknown"
    assert device.attributes("vacuum.types_robot", "fan_speed") == (None,)
    device.check_log()


async def test_humidifiers(device):
    mist = "humidifier.types_mist"
    assert await device.call("humidifier.set_humidity", mist, humidity=65) == ["humidity=65"]
    assert device.attributes(mist, "humidity") == (65,)
    assert await device.call("humidifier.set_mode", mist, mode="Normal") == ["mode=Normal"]
    assert device.attributes(mist, "mode") == ("Normal",)
    assert await device.call("humidifier.turn_off", mist) == ["OFF"]
    assert device.state(mist) == "off"
    assert await device.call("humidifier.turn_on", "humidifier.types_dryer") == ["ON"]
    assert device.state("humidifier.types_dryer") == "on"


async def test_water_heaters(device):
    boiler = "water_heater.types_boiler"
    assert device.attributes(
        boiler, "current_temperature", "temperature", "min_temp", "max_temp", "operation_list"
    ) == (48.5, 55, 35, 65, ["off", "eco", "gas"])
    assert await device.call("water_heater.set_temperature", boiler, temperature=50) == [
        "temperature=50.0"
    ]
    assert device.attributes(boiler, "temperature") == (50,)
    assert await device.call("water_heater.set_operation_mode", boiler, operation_mode="gas") == [
        "mode=gas"
    ]
    assert device.state(boiler) == "gas"
    assert await device.call("water_heater.turn_off", boiler) == ["OFF"]
    assert device.state(boiler) == "off"
    assert await device.call("water_heater.turn_on", boiler) == ["ON"]
    assert device.state(boiler) == "eco"


async def test_dates_and_times(device):
    assert await device.call("date.set_value", "date.types_changed", date="2027-02-28") == [
        "2027-02-28"
    ]
    assert device.state("date.types_changed") == "2027-02-28"
    assert await device.call("time.set_value", "time.types_alarm", time="06:45") == ["06:45:00"]
    assert device.state("time.types_alarm") == "06:45:00"
    await device.call(
        "datetime.set_value", "datetime.types_next", datetime="2027-01-01T00:15:00+05:30"
    )
    assert device.state("datetime.types_next") == "2026-12-31T18:45:00+00:00"


async def test_a_text(device):
    await device.call("text.set_value", "text.types_note", value="a=b, c")
    assert device.state("text.types_note") == "a=b, c"
    assert device.attributes("text.types_note", "max") == (63,)


async def test_a_sensor_with_the_wrong_unit_and_a_number_with_a_tiny_step(device):
    sensor = "sensor.types_formaldehyde"
    assert device.state(sensor) == "12"
    assert device.attributes(sensor, "unit_of_measurement") == ("ppb",)
    assert "device_class" not in device.hass.states.get(sensor).attributes
    assert await device.call("number.set_value", "number.types_factor", value=1.0005) == ["1.0005"]


async def test_an_entity_with_the_name_of_its_device(device):
    assert device.attributes("button.types", "friendly_name") == ("Types",)


def test_the_units_of_each_device_class():
    """The bridge leaves out a class that Home Assistant would refuse with the unit."""
    code = (ROOT / "lib/espnow2mqtt/src/espnow2mqtt/units.cpp").read_text()
    table = code[code.index("kClassUnits[] = {") : code.index("};\n\n// Home")]
    rows = re.findall(r'\{"(\w+)",\s*((?:"[^"]*"\s*)+)\}', table)
    found = {name: set("".join(re.findall('"([^"]*)"', units)).split("|")) for name, units in rows}
    wanted = {name: {unit or "" for unit in units} for name, units in DEVICE_CLASS_UNITS.items()}
    assert {name: units - {""} for name, units in found.items()} == {
        name: units - {""} for name, units in wanted.items()
    }
