"""The MQTT login that a new bridge on Wi-Fi gets.

The user types it when the first bridge is set up. The config entry keeps it for the next bridge,
and for a bridge that has lost its own. A bridge keeps its login in its flash, so a change here
reaches no bridge by itself.
"""

from collections.abc import Mapping
from typing import Any

from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_HOST, CONF_PASSWORD, CONF_PORT, CONF_USERNAME
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.selector import (
    NumberSelector,
    NumberSelectorConfig,
    NumberSelectorMode,
    TextSelector,
    TextSelectorConfig,
    TextSelectorType,
)
import probatio

from .const import DOMAIN

CONF_MQTT = "mqtt"  # in the data of the config entry
DEFAULT_PORT = 1883

type Login = dict[str, Any]


def login_schema() -> probatio.Schema:
    """Return the fields of a form that asks for the login."""
    return probatio.Schema(
        {
            probatio.Optional(CONF_HOST): TextSelector(),
            probatio.Required(CONF_PORT, default=DEFAULT_PORT): NumberSelector(
                NumberSelectorConfig(min=1, max=65535, mode=NumberSelectorMode.BOX)
            ),
            probatio.Optional(CONF_USERNAME): TextSelector(),
            probatio.Optional(CONF_PASSWORD): TextSelector(
                TextSelectorConfig(type=TextSelectorType.PASSWORD)
            ),
        }
    )


def shown_login(login: Mapping[str, Any] | None) -> dict[str, Any]:
    """Return what a form shows of a login. Nobody should see the password again."""
    return {key: value for key, value in (login or {}).items() if key != CONF_PASSWORD}


def login_from_form(user_input: Mapping[str, Any], before: Mapping[str, Any] | None) -> Login:
    """Return the login that somebody typed into a form which showed the one from before."""
    login = {
        CONF_HOST: user_input.get(CONF_HOST, "").strip(),
        CONF_PORT: int(user_input.get(CONF_PORT, DEFAULT_PORT)),
        CONF_USERNAME: user_input.get(CONF_USERNAME, "").strip(),
        CONF_PASSWORD: user_input.get(CONF_PASSWORD, ""),
    }
    # The form doesn't have the old password. Another broker or user must not get it.
    if (
        before
        and login[CONF_USERNAME]
        and not login[CONF_PASSWORD]
        and shown_login(login) == shown_login(before)
    ):
        login[CONF_PASSWORD] = before.get(CONF_PASSWORD, "")
    return login


def _entry(hass: HomeAssistant) -> ConfigEntry | None:
    return next(iter(hass.config_entries.async_entries(DOMAIN)), None)


@callback
def stored_login(hass: HomeAssistant) -> Login | None:
    """Return the login from an earlier bridge, if somebody has typed one."""
    if (entry := _entry(hass)) and (login := entry.data.get(CONF_MQTT)):
        return dict(login)
    return None


@callback
def async_store_login(hass: HomeAssistant, login: Mapping[str, Any]) -> None:
    """Keep the login for the next bridge."""
    if (entry := _entry(hass)) and entry.data.get(CONF_MQTT) != login:
        hass.config_entries.async_update_entry(entry, data={**entry.data, CONF_MQTT: dict(login)})
