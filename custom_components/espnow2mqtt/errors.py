"""Errors that Home Assistant shows to a person, with their text in translations/."""

from homeassistant.exceptions import HomeAssistantError

from .const import DOMAIN


def error(key: str, **placeholders: str) -> HomeAssistantError:
    """Return an error with the text of that key under "exceptions"."""
    return HomeAssistantError(
        translation_domain=DOMAIN,
        translation_key=key,
        translation_placeholders=placeholders,
    )
