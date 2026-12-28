"""The kinds of entity that this component brings itself, such as a siren or a robot vacuum:
their YAML and their code.
"""

from typing import Any

from esphome import automation
import esphome.codegen as cg
from esphome.components import binary_sensor, number, remote_base, select, sensor, switch
import esphome.config_validation as cv
from esphome.const import (
    CONF_DEVICE_CLASS,
    CONF_HUMIDITY,
    CONF_ICON,
    CONF_ID,
    CONF_KEY,
    CONF_MODE,
    CONF_NAME,
    CONF_STOP_ACTION,
    CONF_SWITCH,
    CONF_TRIGGER_ID,
    CONF_TURN_OFF_ACTION,
    CONF_TURN_ON_ACTION,
    CONF_VOLUME,
)
from esphome.cpp_generator import MockObj
from esphome.types import ConfigType

from .const import (
    CONF_AWAY_AFTER,
    CONF_CLEAN_SPOT_ACTION,
    CONF_DOCK_ACTION,
    CONF_FAN_SPEED_ACTION,
    CONF_FAN_SPEEDS,
    CONF_HUMIDIFIERS,
    CONF_INFRARED,
    CONF_LAWN_MOWERS,
    CONF_LOCATE_ACTION,
    CONF_MESSAGES,
    CONF_ON_MESSAGE,
    CONF_PAUSE_ACTION,
    CONF_PRESENCE,
    CONF_RECEIVER,
    CONF_RUNNING,
    CONF_SIRENS,
    CONF_START_ACTION,
    CONF_TARGET_HUMIDITY,
    CONF_TONES,
    CONF_TRANSMITTER,
    CONF_VACUUMS,
    Humidifier,
    Infrared,
    LawnMower,
    Notifier,
    Presence,
    Siren,
    SirenOnTrigger,
    StateTrigger,
    Vacuum,
)
from .keys import _add_key, _key, _short_text


def _own_entity_schema(entity_class: MockObj, more: dict[Any, Any]) -> cv.Schema:
    """Return the schema of an entity that ESPHome doesn't have, so that this component makes it."""
    return cv.All(
        cv.Schema(
            {
                cv.Required(CONF_ID): cv.declare_id(entity_class),
                cv.Required(CONF_NAME): _short_text,
                cv.Optional(CONF_KEY): _key,
                cv.Optional(CONF_ICON, default=""): cv.icon,
                **more,
            }
        ),
        _add_key,
    )


def _tone(value: Any) -> str:
    value = _short_text(value)
    if value.isdigit():
        raise cv.Invalid(f"'{value}' can't be a tone, because Home Assistant takes it for a number")
    return value


def _trigger(trigger_class: MockObj) -> cv.Schema:
    return automation.validate_automation(
        {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(trigger_class)}, single=True
    )


SIREN_SCHEMA = _own_entity_schema(
    Siren,
    {
        cv.Optional(CONF_TONES, default=[]): cv.ensure_list(_tone),
        cv.Optional(CONF_VOLUME, default=False): cv.boolean,
        cv.Required(CONF_TURN_ON_ACTION): _trigger(SirenOnTrigger),
        cv.Required(CONF_TURN_OFF_ACTION): _trigger(automation.Trigger.template()),
    },
)

# What a robot can do: the actions here, and the names in the library
MOWER_TASKS = {
    CONF_START_ACTION: "start",
    CONF_PAUSE_ACTION: "pause",
    CONF_STOP_ACTION: "stop",
    CONF_DOCK_ACTION: "dock",
}
VACUUM_TASKS = {
    **MOWER_TASKS,
    CONF_CLEAN_SPOT_ACTION: "clean_spot",
    CONF_LOCATE_ACTION: "locate",
}


def _fan_speed(value: Any) -> str:
    value = _short_text(value)
    if value.lower() in VACUUM_TASKS.values() and value.isupper():
        raise cv.Invalid(f"'{value}' can't be a fan speed, because it is a command for the robot")
    return value


def _tasks(tasks: dict[str, str]) -> dict[Any, Any]:
    return {cv.Optional(task): _trigger(automation.Trigger.template()) for task in tasks}


VACUUM_SCHEMA = cv.All(
    _own_entity_schema(
        Vacuum,
        {
            **_tasks(VACUUM_TASKS),
            cv.Inclusive(CONF_FAN_SPEEDS, "fan_speeds and fan_speed_action"): cv.All(
                cv.ensure_list(_fan_speed), cv.Length(min=1)
            ),
            cv.Inclusive(CONF_FAN_SPEED_ACTION, "fan_speeds and fan_speed_action"): _trigger(
                StateTrigger
            ),
        },
    ),
    cv.has_at_least_one_key(*VACUUM_TASKS),
)

LAWN_MOWER_SCHEMA = cv.All(
    _own_entity_schema(LawnMower, _tasks(MOWER_TASKS)), cv.has_at_least_one_key(*MOWER_TASKS)
)

HUMIDIFIER_SCHEMA = _own_entity_schema(
    Humidifier,
    {
        cv.Optional(CONF_DEVICE_CLASS, default="humidifier"): cv.one_of(
            "humidifier", "dehumidifier", lower=True
        ),
        cv.Required(CONF_SWITCH): cv.use_id(switch.Switch),
        cv.Required(CONF_TARGET_HUMIDITY): cv.use_id(number.Number),
        cv.Optional(CONF_HUMIDITY): cv.use_id(sensor.Sensor),
        cv.Optional(CONF_MODE): cv.use_id(select.Select),
        cv.Optional(CONF_RUNNING): cv.use_id(binary_sensor.BinarySensor),
    },
)

INFRARED_SCHEMA = cv.All(
    _own_entity_schema(
        Infrared,
        {
            cv.Optional(CONF_TRANSMITTER): cv.use_id(remote_base.RemoteTransmitterBase),
            cv.Optional(CONF_RECEIVER): cv.use_id(remote_base.RemoteReceiverBase),
        },
    ),
    cv.has_exactly_one_key(CONF_TRANSMITTER, CONF_RECEIVER),
)

MESSAGE_SCHEMA = _own_entity_schema(
    Notifier, {cv.Required(CONF_ON_MESSAGE): _trigger(StateTrigger)}
)

PRESENCE_SCHEMA = _own_entity_schema(
    Presence,
    {
        cv.Optional(CONF_AWAY_AFTER, default="10min"): cv.All(
            cv.positive_time_period_seconds,
            cv.Range(min=cv.TimePeriod(seconds=10), max=cv.TimePeriod(days=7)),
        ),
    },
)

# After the others, so that these keep their numbers here, too
OWN_ENTITY_LISTS = {
    CONF_HUMIDIFIERS: HUMIDIFIER_SCHEMA,
    CONF_SIRENS: SIREN_SCHEMA,
    CONF_INFRARED: INFRARED_SCHEMA,
    CONF_MESSAGES: MESSAGE_SCHEMA,
    CONF_PRESENCE: PRESENCE_SCHEMA,
    CONF_VACUUMS: VACUUM_SCHEMA,
    CONF_LAWN_MOWERS: LAWN_MOWER_SCHEMA,
}


async def _add_siren(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID], config[CONF_NAME], config[CONF_ICON])
    await cg.register_component(var, config)
    for tone in config[CONF_TONES]:
        cg.add(var.add_tone(tone))
    cg.add(var.set_has_volume(config[CONF_VOLUME]))
    turn_on = cg.new_Pvariable(config[CONF_TURN_ON_ACTION][CONF_TRIGGER_ID])
    await automation.build_automation(
        turn_on, [(cg.std_string, "tone"), (cg.float_, "volume")], config[CONF_TURN_ON_ACTION]
    )
    turn_off = cg.new_Pvariable(config[CONF_TURN_OFF_ACTION][CONF_TRIGGER_ID])
    await automation.build_automation(turn_off, [], config[CONF_TURN_OFF_ACTION])
    cg.add(var.set_triggers(turn_on, turn_off))


async def _add_robot(config: ConfigType, tasks: dict[str, str]) -> MockObj:
    var = cg.new_Pvariable(config[CONF_ID], config[CONF_NAME], config[CONF_ICON])
    for action, task in tasks.items():
        if action in config:
            trigger = cg.new_Pvariable(config[action][CONF_TRIGGER_ID])
            await automation.build_automation(trigger, [], config[action])
            cg.add(var.add_task(task, trigger))
    return var


async def _add_vacuum(config: ConfigType) -> None:
    var = await _add_robot(config, VACUUM_TASKS)
    if CONF_FAN_SPEEDS in config:
        for speed in config[CONF_FAN_SPEEDS]:
            cg.add(var.add_fan_speed(speed))
        action = config[CONF_FAN_SPEED_ACTION]
        trigger = cg.new_Pvariable(action[CONF_TRIGGER_ID])
        await automation.build_automation(trigger, [(cg.std_string, "x")], action)
        cg.add(var.set_fan_speed_trigger(trigger))


async def _add_humidifier(config: ConfigType) -> None:
    var = cg.new_Pvariable(
        config[CONF_ID],
        config[CONF_NAME],
        config[CONF_ICON],
        config[CONF_DEVICE_CLASS] == "dehumidifier",
        await cg.get_variable(config[CONF_SWITCH]),
        await cg.get_variable(config[CONF_TARGET_HUMIDITY]),
    )
    for part in (CONF_HUMIDITY, CONF_MODE, CONF_RUNNING):
        if part in config:
            cg.add(getattr(var, f"set_{part}")(await cg.get_variable(config[part])))
    cg.add_define("USE_ESPNOW2MQTT_HUMIDIFIER")


async def _add_infrared(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID], config[CONF_NAME], config[CONF_ICON])
    if CONF_TRANSMITTER in config:
        cg.add(var.set_transmitter(await cg.get_variable(config[CONF_TRANSMITTER])))
    else:
        remote_base.add_listener(await cg.get_variable(config[CONF_RECEIVER]), var)
    cg.add_define("USE_ESPNOW2MQTT_INFRARED")


async def _add_message(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID], config[CONF_NAME], config[CONF_ICON])
    trigger = cg.new_Pvariable(config[CONF_ON_MESSAGE][CONF_TRIGGER_ID])
    await automation.build_automation(trigger, [(cg.std_string, "x")], config[CONF_ON_MESSAGE])
    cg.add(var.set_trigger(trigger))


def _add_presence(config: ConfigType) -> None:
    cg.new_Pvariable(
        config[CONF_ID],
        config[CONF_NAME],
        config[CONF_ICON],
        config[CONF_AWAY_AFTER].total_seconds,
    )
