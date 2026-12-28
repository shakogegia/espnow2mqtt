"""The actions and conditions for automations."""

import json
from typing import Any

from esphome import automation
import esphome.codegen as cg
from esphome.components import esp32_camera
import esphome.config_validation as cv
from esphome.const import (
    CONF_ACTION,
    CONF_DATA,
    CONF_DATA_TEMPLATE,
    CONF_ENTITY_ID,
    CONF_EVENT,
    CONF_ID,
    CONF_STATE,
    CONF_TAG,
    CONF_VARIABLES,
)
from esphome.core import ID, Lambda
from esphome.cpp_generator import MockObj, TemplateArgsType
from esphome.types import ConfigType

from .const import (
    CONF_CAMERA,
    CONF_FAN_SPEED,
    MAX_CALL_DATA,
    CallAction,
    ConnectedCondition,
    Espnow2MqttDevice,
    LawnMower,
    LawnMowerStateAction,
    PairAction,
    SendPictureAction,
    Siren,
    SirenOffAction,
    SirenOnAction,
    TagScannedAction,
    Vacuum,
    VacuumStateAction,
)
from .own_entities import _fan_speed
from .values import _dotted_name

# Actions


def _json_value(value: Any) -> Any:
    if isinstance(value, Lambda):
        return cv.lambda_(value)
    try:
        json.dumps(value, allow_nan=False)
    except (TypeError, ValueError) as err:
        raise cv.Invalid(f"Home Assistant can't get this value: {err}") from err
    return value


def _json_text(data: dict[str, Any]) -> str:
    return json.dumps(data, separators=(",", ":"), ensure_ascii=False)


def _call_data(value: Any) -> dict[str, Any]:
    value = cv.Schema({cv.string_strict: _json_value})(value)
    fixed = {key: item for key, item in value.items() if not isinstance(item, Lambda)}
    if (size := len(_json_text(fixed).encode())) > MAX_CALL_DATA:
        raise cv.Invalid(f"The data has {size} bytes as JSON, but only {MAX_CALL_DATA} fit")
    return value


# What a call or an event is for is a part of what the person allowed, so no template names it
TARGETS = {"entity_id", "device_id", "area_id", "floor_id", "label_id", "target"}


def _with_templates(config: ConfigType) -> ConfigType:
    """Check the templates and their variables, as data_template and variables on Wi-Fi."""
    templates = config[CONF_DATA_TEMPLATE]
    if config[CONF_VARIABLES] and not templates:
        raise cv.Invalid(f"'{CONF_VARIABLES}' are for the templates under '{CONF_DATA_TEMPLATE}'")
    if named := TARGETS & templates.keys():
        raise cv.Invalid(
            f"A template can't say what the action is for. Give '{sorted(named)[0]}' a value",
            path=[CONF_DATA_TEMPLATE],
        )
    if both := templates.keys() & config[CONF_DATA].keys():
        raise cv.Invalid(f"'{sorted(both)[0]}' is under '{CONF_DATA}' and '{CONF_DATA_TEMPLATE}'")
    fixed = {key: item for key, item in config[CONF_DATA].items() if not isinstance(item, Lambda)}
    if templates:
        texts = {key: text for key, text in templates.items() if not isinstance(text, Lambda)}
        fixed[CONF_DATA_TEMPLATE] = [texts, dict.fromkeys(config[CONF_VARIABLES], 0)]
    if (size := len(_json_text(fixed).encode())) > MAX_CALL_DATA:
        raise cv.Invalid(f"The data has {size} bytes as JSON, but only {MAX_CALL_DATA} fit")
    return config


# The data of a call or an event. The templates are for Home Assistant to fill in
DATA_SCHEMA = {
    cv.Optional(CONF_DATA, default={}): _call_data,
    cv.Optional(CONF_DATA_TEMPLATE, default={}): cv.Schema(
        {cv.string_strict: cv.templatable(cv.string)}
    ),
    cv.Optional(CONF_VARIABLES, default={}): cv.Schema({cv.validate_id_name: cv.returning_lambda}),
}


async def _add_data(var: MockObj, config: ConfigType, args: TemplateArgsType) -> None:
    for key, value in config[CONF_DATA].items():
        if isinstance(value, Lambda):
            cg.add(var.add_data(key, await cg.process_lambda(value, args)))
        else:
            cg.add(var.add_json(key, _json_text(value)))
    for key, text in config[CONF_DATA_TEMPLATE].items():
        cg.add(var.add_template(key, await cg.templatable(text, args, cg.std_string)))
    for key, value in config[CONF_VARIABLES].items():
        cg.add(var.add_variable(key, await cg.process_lambda(value, args)))


CALL_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.use_id(Espnow2MqttDevice),
            cv.Required(CONF_ACTION): cv.templatable(_dotted_name),
            cv.Optional(CONF_ENTITY_ID): cv.templatable(_dotted_name),
            **DATA_SCHEMA,
        }
    ),
    _with_templates,
)


@automation.register_action("espnow2mqtt_device.call", CallAction, CALL_SCHEMA, synchronous=True)
async def call_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_action(await cg.templatable(config[CONF_ACTION], args, cg.std_string)))
    if CONF_ENTITY_ID in config:
        entity_id = await cg.templatable(config[CONF_ENTITY_ID], args, cg.std_string)
        cg.add(var.set_entity_id(entity_id))
    await _add_data(var, config, args)
    return var


# A device fires an event with a call that has this in place of an action. It is ESPHome's name
# for it, and no action of Home Assistant has that name
EVENT_CALL = "homeassistant.event"
EVENT_PREFIX = "esphome."


def _event_name(value: Any) -> str:
    value = cv.string_strict(value)
    try:
        _dotted_name(value)
    except cv.Invalid as err:
        raise cv.Invalid(f"'{value}' must look like esphome.doorbell, in lowercase") from err
    if not value.startswith(EVENT_PREFIX):
        raise cv.Invalid(f"The name of an event starts with '{EVENT_PREFIX}', as on Wi-Fi")
    return value


EVENT_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.use_id(Espnow2MqttDevice),
            cv.Required(CONF_EVENT): cv.templatable(_event_name),
            **DATA_SCHEMA,
        }
    ),
    _with_templates,
)


@automation.register_action("espnow2mqtt_device.event", CallAction, EVENT_SCHEMA, synchronous=True)
async def event_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    """Fire an event in Home Assistant, as `homeassistant.event` does on Wi-Fi."""
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_action(await cg.templatable(EVENT_CALL, args, cg.std_string)))
    cg.add(var.set_entity_id(await cg.templatable(config[CONF_EVENT], args, cg.std_string)))
    await _add_data(var, config, args)
    return var


@automation.register_action(
    "espnow2mqtt_device.pair",
    PairAction,
    automation.maybe_simple_id({cv.GenerateID(): cv.use_id(Espnow2MqttDevice)}),
    synchronous=True,
)
async def pair_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


@automation.register_condition(
    "espnow2mqtt_device.connected",
    ConnectedCondition,
    automation.maybe_simple_id({cv.GenerateID(): cv.use_id(Espnow2MqttDevice)}),
)
async def connected_to_code(
    config: ConfigType, condition_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(condition_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


@automation.register_action(
    "espnow2mqtt_device.tag_scanned",
    TagScannedAction,
    cv.maybe_simple_value(
        {
            cv.GenerateID(): cv.use_id(Espnow2MqttDevice),
            cv.Required(CONF_TAG): cv.templatable(cv.string_strict),
        },
        key=CONF_TAG,
    ),
    synchronous=True,
)
async def tag_scanned_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add((await cg.get_variable(config[CONF_ID])).set_scans_tags(True))
    cg.add(var.set_tag(await cg.templatable(config[CONF_TAG], args, cg.std_string)))
    return var


@automation.register_action(
    "espnow2mqtt_device.send_picture",
    SendPictureAction,
    cv.maybe_simple_value(
        {
            cv.GenerateID(): cv.use_id(Espnow2MqttDevice),
            cv.Required(CONF_CAMERA): cv.use_id(esp32_camera.ESP32Camera),
        },
        key=CONF_CAMERA,
    ),
    synchronous=True,
)
async def send_picture_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_camera(await cg.get_variable(config[CONF_CAMERA])))
    return var


SIREN_ACTION_SCHEMA = automation.maybe_simple_id({cv.Required(CONF_ID): cv.use_id(Siren)})


@automation.register_action(
    "espnow2mqtt_device.siren_on", SirenOnAction, SIREN_ACTION_SCHEMA, synchronous=True
)
@automation.register_action(
    "espnow2mqtt_device.siren_off", SirenOffAction, SIREN_ACTION_SCHEMA, synchronous=True
)
async def siren_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


# Working is cleaning or mowing
ROBOT_STATES = ("docked", "paused", "idle", "returning", "error")


@automation.register_action(
    "espnow2mqtt_device.vacuum_state",
    VacuumStateAction,
    cv.All(
        cv.Schema(
            {
                cv.Required(CONF_ID): cv.use_id(Vacuum),
                cv.Optional(CONF_STATE): cv.templatable(cv.one_of("cleaning", *ROBOT_STATES)),
                cv.Optional(CONF_FAN_SPEED): cv.templatable(_fan_speed),
            }
        ),
        cv.has_at_least_one_key(CONF_STATE, CONF_FAN_SPEED),
    ),
    synchronous=True,
)
@automation.register_action(
    "espnow2mqtt_device.lawn_mower_state",
    LawnMowerStateAction,
    cv.Schema(
        {
            cv.Required(CONF_ID): cv.use_id(LawnMower),
            cv.Required(CONF_STATE): cv.templatable(cv.one_of("mowing", *ROBOT_STATES)),
        }
    ),
    synchronous=True,
)
async def robot_state_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    for value in (CONF_STATE, CONF_FAN_SPEED):
        if value in config:
            text = await cg.templatable(config[value], args, cg.std_string)
            cg.add(getattr(var, f"set_{value}")(text))
    return var
