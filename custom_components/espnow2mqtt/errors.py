"""Errors that Home Assistant shows to a person, with their text in translations/."""

from homeassistant.components import mqtt
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError

from .const import DOMAIN


def error(key: str, **placeholders: str) -> HomeAssistantError:
    """Return an error with the text of that key under "exceptions"."""
    return HomeAssistantError(
        translation_domain=DOMAIN,
        translation_key=key,
        translation_placeholders=placeholders,
    )


def need_mqtt(hass: HomeAssistant) -> None:
    """Raise the error for a person if Home Assistant has no connection to the broker."""
    if not mqtt.is_connected(hass):
        raise error("mqtt_disconnected")
