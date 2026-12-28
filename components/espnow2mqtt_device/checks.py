"""What is checked when the whole config is known."""

import logging

from esphome.components.adc import ESP32_VARIANT_ADC2_PIN_TO_CHANNEL
from esphome.components.esp32 import get_esp32_variant
import esphome.config_validation as cv
from esphome.const import (
    CONF_ACTION,
    CONF_ACTIONS,
    CONF_DEVICE_CLASS,
    CONF_EXPIRE_AFTER,
    CONF_ID,
    CONF_KEY,
    CONF_NUMBER,
    CONF_PIN,
    CONF_PLATFORM,
    CONF_RUN_DURATION,
    CONF_SLEEP_DURATION,
)
from esphome.core import CORE
import esphome.final_validate as fv
from esphome.types import ConfigType

from .const import (
    CONF_ALARM_CONTROL_PANELS,
    CONF_AWAY_AFTER,
    CONF_COVERS,
    CONF_DEEP_SLEEP_ID,
    CONF_LIVE_LOG,
    CONF_LOCKS,
    CONF_PAIRING_CODE,
    CONF_PRESENCE,
    CONF_PRODUCT,
    CONF_RELAY,
    CONF_RELAY_SWITCH,
    CONF_SLEEP_SWITCH,
    CONF_SLEEP_WHEN_DELIVERED,
    CONF_UPDATES,
    DOORS,
    MAX_DESCRIPTION,
    MAX_ENTITIES,
    OLD_MAX_DESCRIPTION,
    OWN_ENTITIES,
)
from .entities import (
    _check_choices,
    _check_watched,
    _description_size,
    _entities,
    _is_automatic,
    _own_keys,
    _warn_about_the_rest,
    _with_all_entities,
)
from .values import RISK, _product

_LOGGER = logging.getLogger(__name__)


def _opens_a_door(config: ConfigType, full_config: ConfigType) -> bool:
    doors = [
        cover[CONF_ID]
        for cover in full_config.get("cover", [])
        if cover.get(CONF_DEVICE_CLASS) in DOORS
    ]
    return bool(config[CONF_LOCKS]) or any(
        entity[CONF_ID] in doors for entity in config[CONF_COVERS]
    )


def _warn_about_analog_pins(config: ConfigType, full_config: ConfigType) -> None:
    """Name the pins that some chips can't measure while the radio is on."""
    # With this option, the radio starts after the readings
    if config[CONF_SLEEP_WHEN_DELIVERED] or not CORE.is_esp32:
        return
    shared = ESP32_VARIANT_ADC2_PIN_TO_CHANNEL.get(get_esp32_variant(), {})
    for entry in full_config.get("sensor", []):
        pin = entry.get(CONF_PIN) if entry.get(CONF_PLATFORM) == "adc" else None
        if isinstance(pin, dict) and pin.get(CONF_NUMBER) in shared:
            _LOGGER.warning(
                "The 'adc' sensor on GPIO%s can fail, because this chip measures that pin with "
                "a part that the radio needs. See 'Pins' on "
                "https://shakogegia.github.io/espnow2mqtt/boards#pins for the pins that work",
                pin[CONF_NUMBER],
            )


def _product_of(updates: ConfigType) -> str:
    return updates.get(CONF_PRODUCT) or CORE.name.replace("-", "_")


def _final_validate(config: ConfigType) -> ConfigType:
    full_config = fv.full_config.get()
    if _is_automatic(config):
        config = _with_all_entities(config, full_config)
    own = _own_keys(config, full_config)
    for name, index, entity in _entities(config):
        if (key := entity[CONF_KEY]) in own:
            raise cv.Invalid(
                f"The device has an entity '{OWN_ENTITIES[key]}' with the key '{key}' already. "
                "Give this one another key with 'key:'",
                path=[name, index],
            )
    actions = config[CONF_ACTIONS]
    for index, action in enumerate(actions):
        if (key := action[CONF_ACTION]) in own:
            raise cv.Invalid(
                f"The device has an entity '{OWN_ENTITIES[key]}' with the key '{key}' already. "
                "Give this action another name",
                path=[CONF_ACTIONS, index, CONF_ACTION],
            )
    if (total := len(_entities(config)) + len(actions) + len(own)) > MAX_ENTITIES:
        what = "entities and actions" if actions else "entities"
        raise cv.Invalid(
            f"A device can have {MAX_ENTITIES} {what}, not {total}. "
            f"It adds {len(own)} by itself: {', '.join(OWN_ENTITIES[key] for key in sorted(own))}"
        )
    _warn_about_the_rest(config, full_config)
    _check_watched(config, full_config)
    _check_choices(config, full_config)
    if (size := _description_size(config, full_config)) > MAX_DESCRIPTION:
        raise cv.Invalid(
            f"The names, units and so on of {len(_entities(config))} entities take {size} bytes or "
            f"more, but a bridge keeps only {MAX_DESCRIPTION} for each device. Give 'internal: true' "
            "to entities that you don't need in Home Assistant, or use shorter names and ids"
        )
    if size > OLD_MAX_DESCRIPTION:
        _LOGGER.warning(
            "This device has so many entities that it needs a bridge with version 0.33.0 or later. "
            "An older one doesn't show it in Home Assistant, so update the bridge first"
        )

    if CONF_PAIRING_CODE not in config and _opens_a_door(config, full_config):
        _LOGGER.warning(
            "This device can open a door and has no 'pairing_code'. Until it is paired, and after "
            "'Forget device', any bridge near it can pair with it and open the door. A code "
            "changes nothing for a device that is already paired"
        )

    if CONF_PAIRING_CODE not in config and config[CONF_ALARM_CONTROL_PANELS]:
        _LOGGER.warning(
            "This device has an alarm and no 'pairing_code'. Until it is paired, and after 'Forget "
            "device', any bridge near it can pair with it, see the alarm and use it"
        )

    _warn_about_analog_pins(config, full_config)

    if CONF_UPDATES in config:
        with cv.prepend_path([CONF_UPDATES, CONF_PRODUCT]):
            _product(_product_of(config[CONF_UPDATES]))
        if CORE.is_esp8266:
            _LOGGER.warning(
                "%s. Try each new firmware on a device within reach first%s",
                RISK,
                ", and don't update with a weak battery" if CONF_DEEP_SLEEP_ID in config else "",
            )

    for presence in config[CONF_PRESENCE]:
        sleeps = full_config.get("deep_sleep", {}).get(CONF_SLEEP_DURATION)
        if sleeps and sleeps.total_seconds * 2 > presence[CONF_AWAY_AFTER].total_seconds:
            _LOGGER.warning(
                "The device sleeps for %s, so 'away_after: %s' says that it is away as soon as one "
                "packet gets lost. Make it at least two times as long",
                sleeps,
                presence[CONF_AWAY_AFTER],
            )

    if config[CONF_LIVE_LOG]:
        if "logger" not in full_config:
            raise cv.Invalid("A live log needs ESPHome's 'logger'", path=[CONF_LIVE_LOG])
        if CONF_DEEP_SLEEP_ID in config and CONF_SLEEP_SWITCH not in config:
            raise cv.Invalid(
                "Only a device that is always on has a live log, so with 'deep_sleep' it also "
                "needs a 'sleep_switch'",
                path=[CONF_LIVE_LOG],
            )
    if config[CONF_RELAY] and CONF_DEEP_SLEEP_ID in config:
        raise cv.Invalid(
            "A relay must always be on, so it can't have 'deep_sleep'", path=[CONF_RELAY]
        )
    if CONF_RELAY_SWITCH in config:
        if config[CONF_RELAY]:
            raise cv.Invalid(
                "With 'relay: true' the device is always a relay. Remove one of the two",
                path=[CONF_RELAY_SWITCH],
            )
        if CONF_DEEP_SLEEP_ID in config and CONF_SLEEP_SWITCH not in config:
            raise cv.Invalid(
                "A relay must always be on, so with 'deep_sleep' it also needs a 'sleep_switch'",
                path=[CONF_RELAY_SWITCH],
            )

    sleep = full_config.get("deep_sleep", {}).get(CONF_SLEEP_DURATION)
    expire_after = config.get(CONF_EXPIRE_AFTER)
    if sleep and expire_after and expire_after.total_seconds < 2 * sleep.total_seconds:
        _LOGGER.warning(
            "'expire_after' is %s and the device sleeps for %s. One late or lost report then makes "
            "its sensors unavailable. Set 'expire_after' to at least two or three times the sleep",
            expire_after,
            sleep,
        )

    if CONF_SLEEP_SWITCH in config and CONF_DEEP_SLEEP_ID not in config:
        raise cv.Invalid("This needs the 'deep_sleep' component", path=[CONF_SLEEP_SWITCH])

    if config[CONF_SLEEP_WHEN_DELIVERED]:
        path = [CONF_SLEEP_WHEN_DELIVERED]
        if CONF_DEEP_SLEEP_ID not in config:
            raise cv.Invalid("This needs the 'deep_sleep' component", path=path)
        if CONF_RUN_DURATION not in full_config["deep_sleep"]:
            raise cv.Invalid(
                "This needs a 'run_duration' under 'deep_sleep', or a sensor that fails "
                "keeps the device awake",
                path=path,
            )
    return config
