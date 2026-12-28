import time
from typing import Any

from esphome.const import __version__ as ESPHOME_VERSION
from esphome.core import EsphomeError

# Before the imports that an older one doesn't have, or it would only name the first of them
if tuple(int(part) for part in ESPHOME_VERSION.split(".")[:2]) < (2026, 12):
    raise EsphomeError(
        f"espnow2mqtt needs ESPHome 2026.12 or later, and this is {ESPHOME_VERSION}. Update ESPHome first."
    )

from esphome import automation
import esphome.codegen as cg
from esphome.components import switch
from esphome.components.deep_sleep import DeepSleepComponent
from esphome.components.esp32 import (
    add_idf_sdkconfig_option,
    idf_version,
    only_on_variant,
    request_wifi,
    require_mbedtls_curve25519,
    require_mbedtls_ecp,
    require_mbedtls_sha512,
    require_mbedtls_tls_extras,
)
from esphome.components.esp32.const import VARIANT_ESP32C2
from esphome.components.esp8266.const import reserve_preferences
from esphome.components.logger import request_log_listener
from esphome.components.wifi import NO_WIFI_VARIANTS
import esphome.config_validation as cv
from esphome.const import (
    CONF_ACTION,
    CONF_ACTIONS,
    CONF_ATTRIBUTE,
    CONF_ENTITY_ID,
    CONF_EXPIRE_AFTER,
    CONF_ID,
    CONF_KEY,
    CONF_ON_CONNECT,
    CONF_ON_DISCONNECT,
    CONF_ON_VALUE,
    CONF_PLATFORM,
    CONF_SLEEP_DURATION,
    CONF_TRIGGER_ID,
    CONF_VARIABLES,
    CONF_VERSION,
    PLATFORM_ESP32,
    PLATFORM_ESP8266,
)
from esphome.core import CORE
from esphome.cpp_generator import MockObj
from esphome.types import ConfigType

from . import actions  # noqa: F401 - it adds them to ESPHome
from .checks import _final_validate, _product_of
from .const import (
    CONF_ACCEPT_RISK,
    CONF_BUILD,
    CONF_CAMERAS,
    CONF_DEEP_SLEEP_ID,
    CONF_FLASH_LIGHTS,
    CONF_HUMIDIFIERS,
    CONF_INFRARED,
    CONF_LAWN_MOWERS,
    CONF_LIVE_LOG,
    CONF_LONG_RANGE,
    CONF_MESSAGES,
    CONF_OPTIONAL,
    CONF_PAIRING_CODE,
    CONF_PRESENCE,
    CONF_PRODUCT,
    CONF_PUBLIC_KEY,
    CONF_RELAY,
    CONF_RELAY_SWITCH,
    CONF_SEND_WARNINGS,
    CONF_SIRENS,
    CONF_SLEEP_SWITCH,
    CONF_SLEEP_WHEN_DELIVERED,
    CONF_UPDATES,
    CONF_VACUUMS,
    CONF_WATCH,
    ENTITY_LISTS,
    FLASH_BYTES,
    FOUND_BYTES,
    LIBRARY,
    MAX_ACTION_VALUES,
    MAX_STRING,
    NETWORK_PLATFORMS,
    NETWORK_USERS,
    NETWORKS,
    RADIO_USERS,
    RTC_BYTES,
    ActionTrigger,
    Espnow2MqttDevice,
    StateTrigger,
)
from .entities import _check_entities, _entities, _is_automatic, _with_all_entities
from .keys import _entity_schema, _key
from .own_entities import (
    MOWER_TASKS,
    OWN_ENTITY_LISTS,
    _add_humidifier,
    _add_infrared,
    _add_message,
    _add_presence,
    _add_robot,
    _add_siren,
    _add_vacuum,
)
from .values import (
    _accept_risk,
    _attribute,
    _dotted_name,
    _pairing_code,
    _product,
    _public_key,
    _version,
)


def _in_config_for_wifi(raw_config: ConfigType) -> list[str]:
    """Return what has to go, as somebody finds it in the YAML."""
    unusable = RADIO_USERS
    if not any(network in raw_config for network in NETWORKS):
        unusable += NETWORK_USERS
    found = [name for name in unusable if name in raw_config]
    if unusable == RADIO_USERS:
        return found
    for domain, platforms in NETWORK_PLATFORMS.items():
        entries = raw_config.get(domain) or []
        for entry in entries if isinstance(entries, list) else [entries]:
            platform = entry.get(CONF_PLATFORM) if isinstance(entry, dict) else None
            if platform in platforms and (name := f"{domain}.{platform}") not in found:
                found.append(name)
    return found


def AUTO_LOAD() -> list[str]:
    """Return what this component needs, and for a config that it refuses, what the rest needs.

    ESPHome looks for missing components first and stops there. It would only say that something
    such as "api" requires "network", and not that it has to go.
    """
    if _in_config_for_wifi(CORE.raw_config or {}):
        return ["json", "network", "wifi", "api", "ota"]
    return ["json"]


def _no_network(config: ConfigType) -> ConfigType:
    """Refuse a config that is still for Wi-Fi, with everything that has to go at once."""
    if found := _in_config_for_wifi(CORE.raw_config or {}):
        *others, last = (f"'{name}'" for name in found)
        names = f"{', '.join(others)} and {last}" if others else last
        raise cv.Invalid(
            f"espnow2mqtt_device uses the radio itself and has no network, so remove {names}. The "
            "device reaches Home Assistant through the bridge. What to use instead: "
            "https://shakogegia.github.io/espnow2mqtt/esphome#change"
        )
    return config


UPDATES_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_PRODUCT): _product,  # the name of the device
        cv.Optional(CONF_BUILD): cv.int_range(min=1, max=0xFFFFFFFF),  # the time of the build
        cv.Optional(CONF_VERSION, default=""): _version,
        cv.Required(CONF_PUBLIC_KEY): _public_key,
        cv.Optional(CONF_ACCEPT_RISK, default=False): cv.boolean,
    }
)


WATCH_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_ENTITY_ID): _dotted_name,
        cv.Optional(CONF_ATTRIBUTE): _attribute,
        cv.Required(CONF_ON_VALUE): automation.validate_automation(
            {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(StateTrigger)}, single=True
        ),
    }
)

# What Home Assistant can give an action, as under `api:`. A list can't come through the bridge
ACTION_TYPES = {"bool": cg.bool_, "int": cg.int32, "float": cg.float_, "string": cg.std_string}


def _action_variables(value: Any) -> dict[str, str]:
    value = cv.Schema({cv.validate_id_name: cv.one_of(*ACTION_TYPES, lower=True)})(value)
    if len(value) > MAX_ACTION_VALUES:
        raise cv.Invalid(f"An action can have {MAX_ACTION_VALUES} variables, not {len(value)}")
    for name, kind in value.items():
        # The device names each one to the bridge as name:type
        if len(f"{name}:{kind}") > MAX_STRING:
            raise cv.Invalid(f"The name '{name}' is too long", path=[name])
    return value


ACTIONS_SCHEMA = automation.validate_automation(
    {
        cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(ActionTrigger),
        cv.Required(CONF_ACTION): _key,
        cv.Optional(CONF_VARIABLES, default={}): _action_variables,
    }
)

CONNECTION_AUTOMATION = automation.validate_automation(
    {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(automation.Trigger.template())}, single=True
)


def _chip_with_wifi(config: ConfigType) -> ConfigType:
    if CORE.is_esp8266:
        return config
    return only_on_variant(unsupported=list(NO_WIFI_VARIANTS), msg_prefix="ESP-NOW")(config)


def _long_range(value: object) -> bool:
    value = cv.boolean(value)
    if not value:
        return value
    if CORE.is_esp8266:
        raise cv.Invalid("An ESP8266 doesn't have Long Range mode. Any ESP32 but the ESP32-C2 does")
    return only_on_variant(unsupported=[VARIANT_ESP32C2], msg_prefix="Long Range mode")(value)


CONFIG_SCHEMA = cv.All(
    _no_network,
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Espnow2MqttDevice),
            cv.Optional(CONF_PAIRING_CODE): cv.sensitive(_pairing_code),
            cv.Optional(CONF_EXPIRE_AFTER): cv.All(
                cv.positive_time_period_seconds,
                cv.Range(min=cv.TimePeriod(seconds=1), max=cv.TimePeriod(seconds=65535)),
            ),
            **{
                cv.Optional(name, default=[]): cv.ensure_list(_entity_schema(name, entity_class))
                for name, entity_class in ENTITY_LISTS.items()
            },
            **{
                cv.Optional(name, default=[]): cv.ensure_list(schema)
                for name, schema in OWN_ENTITY_LISTS.items()
            },
            cv.Optional(CONF_RELAY, default=False): cv.boolean,
            cv.Optional(CONF_LONG_RANGE, default=False): _long_range,
            cv.Optional(CONF_FLASH_LIGHTS, default=False): cv.boolean,
            cv.Optional(CONF_RELAY_SWITCH): cv.use_id(switch.Switch),
            cv.Optional(CONF_UPDATES): cv.All(UPDATES_SCHEMA, _accept_risk),
            cv.Optional(CONF_WATCH, default=[]): cv.ensure_list(WATCH_SCHEMA),
            cv.Optional(CONF_ACTIONS, default=[]): ACTIONS_SCHEMA,
            cv.OnlyWith(CONF_DEEP_SLEEP_ID, "deep_sleep"): cv.use_id(DeepSleepComponent),
            cv.Optional(CONF_SLEEP_WHEN_DELIVERED, default=False): cv.boolean,
            cv.Optional(CONF_SEND_WARNINGS, default=True): cv.boolean,
            cv.Optional(CONF_LIVE_LOG, default=False): cv.boolean,
            cv.Optional(CONF_SLEEP_SWITCH): cv.use_id(switch.Switch),
            cv.Optional(CONF_ON_CONNECT): CONNECTION_AUTOMATION,
            cv.Optional(CONF_ON_DISCONNECT): CONNECTION_AUTOMATION,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _check_entities,
    cv.only_on([PLATFORM_ESP32, PLATFORM_ESP8266]),
    _chip_with_wifi,
)


FINAL_VALIDATE_SCHEMA = _final_validate


def _add_rollback() -> None:
    require_mbedtls_ecp()  # to check the signature
    # ESPHome keeps every firmware that starts, but this one first has to reach the bridge.
    # The names are the same as with ESPHome's own enable_ota_rollback, which is only for 'ota'
    cg.add_define("USE_OTA_ROLLBACK")
    if idf_version() >= cv.Version(6, 2, 0):
        add_idf_sdkconfig_option("CONFIG_BOOTLOADER_APP_ROLLBACK", True)
        add_idf_sdkconfig_option("CONFIG_BOOTLOADER_APP_ROLLBACK_CONFIRM_BY_APP", True)
    else:
        add_idf_sdkconfig_option("CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE", True)


def _add_updates(var: MockObj, updates: ConfigType) -> None:
    if CORE.is_esp32:
        _add_rollback()
    # Not in the schema, because ESPHome can keep a checked configuration for later
    build = updates.get(CONF_BUILD) or int(time.time())
    # Home Assistant and tools/ota.py find this in the binary
    fields = ", ".join(
        str(cg.safe_exp(value))
        for value in (
            "e2m-firmware-1",
            _product_of(updates),
            updates[CONF_VERSION],
            updates[CONF_PUBLIC_KEY],
        )
    )
    cg.add_global(
        cg.RawStatement(f"static const e2m::Updates espnow2mqtt_updates = {{{fields}, {build}u}};")
    )
    cg.add(var.set_updates(cg.RawExpression("&espnow2mqtt_updates")))


async def to_code(config: ConfigType) -> None:
    # PlatformIO copies a file:// library once, and would keep the old code after an update
    cg.add_library("espnow2mqtt", None, LIBRARY.as_uri().replace("file://", "symlink://", 1))
    if CORE.is_esp8266:
        reserve_preferences(1, FLASH_BYTES, in_flash=True)
        reserve_preferences(1, RTC_BYTES, in_flash=False)
        if any(entity.get(CONF_OPTIONAL) for _, _, entity in _entities(config)):
            reserve_preferences(1, FOUND_BYTES, in_flash=True)
    else:
        request_wifi()
        require_mbedtls_curve25519()
        require_mbedtls_sha512()
        require_mbedtls_tls_extras(["CONFIG_MBEDTLS_CCM_C"])

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    if CONF_PAIRING_CODE in config:
        cg.add(var.set_pairing_code(config[CONF_PAIRING_CODE]))
    # The `area` of `esphome:`, which Home Assistant suggests for a new device as on Wi-Fi
    if CORE.area:
        cg.add(var.set_area(CORE.area))
    if CONF_EXPIRE_AFTER in config:
        cg.add(var.set_expire_after(config[CONF_EXPIRE_AFTER].total_seconds))
    if CONF_DEEP_SLEEP_ID in config:
        deep_sleep = await cg.get_variable(config[CONF_DEEP_SLEEP_ID])
        sleep = CORE.config["deep_sleep"].get(CONF_SLEEP_DURATION)
        cg.add(var.set_deep_sleep(deep_sleep, sleep.total_milliseconds if sleep else 0))
        cg.add(var.set_sleep_when_delivered(config[CONF_SLEEP_WHEN_DELIVERED]))
        if CORE.is_esp32:
            # Or the bootloader reads the whole firmware at every wake to check it. Any other
            # start still does, and Arduino has the same setting
            add_idf_sdkconfig_option("CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP", True)
    if CONF_SLEEP_SWITCH in config:
        cg.add(var.set_sleep_switch(await cg.get_variable(config[CONF_SLEEP_SWITCH])))

    if (config[CONF_SEND_WARNINGS] or config[CONF_LIVE_LOG]) and "logger" in CORE.config:
        # This line runs before any setup(), so Home Assistant also gets what goes wrong there
        request_log_listener()
        cg.add_define("USE_ESPNOW2MQTT_LOG")
        cg.add(var.listen_to_log(config[CONF_SEND_WARNINGS], config[CONF_LIVE_LOG]))

    if config[CONF_RELAY]:
        cg.add(var.set_relay(True))
    if config[CONF_LONG_RANGE]:
        cg.add(var.set_long_range(True))
    if config[CONF_FLASH_LIGHTS]:
        cg.add(var.set_flash_lights(True))
    if CONF_RELAY_SWITCH in config:
        cg.add(var.set_relay_switch(await cg.get_variable(config[CONF_RELAY_SWITCH])))

    if CONF_UPDATES in config:
        _add_updates(var, config[CONF_UPDATES])

    if _is_automatic(config):
        config = _with_all_entities(config, CORE.config)
    for humidifier in config[CONF_HUMIDIFIERS]:
        await _add_humidifier(humidifier)
    for siren in config[CONF_SIRENS]:
        await _add_siren(siren)
    for infrared in config[CONF_INFRARED]:
        await _add_infrared(infrared)
    for message in config[CONF_MESSAGES]:
        await _add_message(message)
    for presence in config[CONF_PRESENCE]:
        _add_presence(presence)
    for vacuum in config[CONF_VACUUMS]:
        await _add_vacuum(vacuum)
    for mower in config[CONF_LAWN_MOWERS]:
        await _add_robot(mower, MOWER_TASKS)

    if config[CONF_CAMERAS]:
        # Without it, the camera hands out the frame that it took right after the last picture
        cg.add_define("USE_ESP32_CAMERA_CAPTURE")
    for _, _, entity in _entities(config):
        cg.add(var.add(entity[CONF_KEY], await cg.get_variable(entity[CONF_ID])))
        if entity.get(CONF_OPTIONAL):
            cg.add(var.make_optional())

    for action in config[CONF_ACTIONS]:
        variables = action[CONF_VARIABLES]
        types = [ACTION_TYPES[kind] for kind in variables.values()]
        trigger = cg.new_Pvariable(
            action[CONF_TRIGGER_ID], cg.TemplateArguments(*types), list(variables)
        )
        await automation.build_automation(trigger, list(zip(types, variables)), action)
        cg.add(var.add(action[CONF_ACTION], trigger))

    for watch in config[CONF_WATCH]:
        path = watch[CONF_ENTITY_ID]
        if CONF_ATTRIBUTE in watch:
            path += f"#{watch[CONF_ATTRIBUTE]}"
        trigger = cg.new_Pvariable(watch[CONF_ON_VALUE][CONF_TRIGGER_ID])
        cg.add(var.add_watch(path, trigger))
        await automation.build_automation(trigger, [(cg.std_string, "x")], watch[CONF_ON_VALUE])

    for name, setter in (
        (CONF_ON_CONNECT, var.set_on_connect),
        (CONF_ON_DISCONNECT, var.set_on_disconnect),
    ):
        if name in config:
            trigger = cg.new_Pvariable(config[name][CONF_TRIGGER_ID])
            cg.add(setter(trigger))
            await automation.build_automation(trigger, [], config[name])
