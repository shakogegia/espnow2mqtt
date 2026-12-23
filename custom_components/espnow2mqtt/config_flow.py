"""Adds the integration. There is nothing to fill in."""

from typing import Any

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigFlow, ConfigFlowResult
from homeassistant.helpers.service_info.mqtt import MqttServiceInfo

from .const import DOMAIN


class Espnow2MqttConfigFlow(ConfigFlow, domain=DOMAIN):
    """Starts by hand, or when a bridge appears on MQTT."""

    VERSION = 1

    async def async_step_mqtt(self, discovery_info: MqttServiceInfo) -> ConfigFlowResult:
        """Offer the page when a bridge says that it is online."""
        if discovery_info.payload != "online":
            return self.async_abort(reason="no_bridge")
        await self.async_set_unique_id(DOMAIN)
        self._abort_if_unique_id_configured()
        self._set_confirm_only()
        return await self.async_step_confirm()

    async def async_step_confirm(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Ask before adding what nobody asked for."""
        if user_input is None:
            return self.async_show_form(step_id="confirm")
        return self.async_create_entry(title="ESP-NOW", data={})

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Add it by hand, also before there is a bridge."""
        if not self.hass.config_entries.async_loaded_entries(mqtt.DOMAIN):
            return self.async_abort(reason="mqtt_missing")
        await self.async_set_unique_id(DOMAIN, raise_on_progress=False)
        self._abort_if_unique_id_configured()
        if user_input is None:
            return self.async_show_form(step_id="user")
        return self.async_create_entry(title="ESP-NOW", data={})
