"""Adds the integration, and sets up a new bridge. There is nothing to fill in."""

import asyncio
import logging
from typing import Any

from homeassistant.components import mqtt
from homeassistant.config_entries import (
    SOURCE_MQTT,
    SOURCE_ZEROCONF,
    ConfigEntry,
    ConfigFlow,
    ConfigFlowResult,
    OptionsFlowWithReload,
)
from homeassistant.core import callback
from homeassistant.helpers.device_registry import format_mac
from homeassistant.helpers.service_info.mqtt import MqttServiceInfo
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo
import probatio

from .const import CONF_REPORT_PROBLEMS, DOMAIN
from .handover import HandoverError, async_hand_over

_LOGGER = logging.getLogger(__name__)

# After a start of Home Assistant, a bridge can answer on the network before MQTT is ready
KNOWN_TIMEOUT = 15  # seconds


class Espnow2MqttConfigFlow(ConfigFlow, domain=DOMAIN):
    """Starts by hand, when a bridge appears on MQTT, or when a new one is on the network."""

    VERSION = 1

    def __init__(self) -> None:
        """Start without a bridge."""
        self._found: ZeroconfServiceInfo | None = None
        self._task: asyncio.Task[None] | None = None
        self._error: HandoverError | None = None

    @staticmethod
    @callback
    def async_get_options_flow(config_entry: ConfigEntry) -> "Espnow2MqttOptionsFlow":
        """Return the options."""
        return Espnow2MqttOptionsFlow()

    # A bridge that has its MQTT login already

    async def async_step_mqtt(self, discovery_info: MqttServiceInfo) -> ConfigFlowResult:
        """Offer the page when a bridge says that it is online."""
        if discovery_info.payload != "online":
            return self.async_abort(reason="no_bridge")
        await self.async_set_unique_id(DOMAIN)
        self._abort_if_unique_id_configured()
        if self._others(SOURCE_ZEROCONF):
            return self.async_abort(reason="already_in_progress")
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

    # A new bridge

    async def async_step_zeroconf(self, discovery_info: ZeroconfServiceInfo) -> ConfigFlowResult:
        """Offer to set up a bridge that is on the network but not on MQTT."""
        properties = discovery_info.properties
        if not (mac := properties.get("mac")):
            return self.async_abort(reason="no_bridge")
        await self.async_set_unique_id(format_mac(mac))
        if self._others(SOURCE_MQTT) or await self._async_is_on_mqtt(mac.lower()):
            return self.async_abort(reason="already_configured")
        self._found = discovery_info
        name = properties.get("friendly_name") or "ESP-NOW Bridge"
        self.context["title_placeholders"] = {"name": name}
        self._set_confirm_only()
        return await self.async_step_bridge()

    async def _async_is_on_mqtt(self, mac: str) -> bool:
        for entry in self.hass.config_entries.async_loaded_entries(DOMAIN):
            try:
                async with asyncio.timeout(KNOWN_TIMEOUT):
                    while not entry.runtime_data.is_online(mac):
                        await asyncio.sleep(0.5)
                return True
            except TimeoutError:
                return False
        return False

    async def async_step_bridge(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Ask, and show what went wrong the last time."""
        if user_input is not None:
            return await self.async_step_connect()
        error, self._error = self._error, None
        return self.async_show_form(
            step_id="bridge",
            errors={"base": error.key} if error else None,
            description_placeholders={
                **self.context["title_placeholders"],
                "detail": error.detail if error else "",
            },
        )

    async def async_step_connect(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Hand over the MQTT login, which can take a minute."""
        if self._task is None:
            # A task that ends before the progress shows would run again and again, because
            # Home Assistant then repeats the button press
            self._task = self.hass.async_create_task(
                async_hand_over(self.hass, self.unique_id, self._found), eager_start=False
            )
        if not self._task.done():
            return self.async_show_progress(
                step_id="connect",
                progress_action="connect",
                description_placeholders=self.context["title_placeholders"],
                progress_task=self._task,
            )
        task, self._task = self._task, None
        try:
            task.result()
        except HandoverError as err:
            if err.key == "own_login":
                # Its owner wrote the login into its YAML
                return self.async_show_progress_done(next_step_id="finish")
            self._error = err
            return self.async_show_progress_done(next_step_id="bridge")
        except Exception:
            _LOGGER.exception("Can't set up the bridge")
            self._error = HandoverError("unknown")
            return self.async_show_progress_done(next_step_id="bridge")
        return self.async_show_progress_done(next_step_id="finish")

    async def async_step_finish(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Add the page, unless it is there from an earlier bridge."""
        await self.async_set_unique_id(DOMAIN, raise_on_progress=False)
        self._abort_if_unique_id_configured(
            error="bridge_connected", description_placeholders=self.context["title_placeholders"]
        )
        for flow in self._others(SOURCE_MQTT):
            self.hass.config_entries.flow.async_abort(flow["flow_id"])
        return self.async_create_entry(title="ESP-NOW", data={})

    def _others(self, source: str) -> list[Any]:
        return [
            flow
            for flow in self._async_in_progress(include_uninitialized=True)
            if flow["context"]["source"] == source
        ]


class Espnow2MqttOptionsFlow(OptionsFlowWithReload):
    """Lets people turn off the messages about problems."""

    async def async_step_init(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Show the one option."""
        if user_input is not None:
            return self.async_create_entry(data=user_input)
        reports = self.config_entry.options.get(CONF_REPORT_PROBLEMS, True)
        return self.async_show_form(
            step_id="init",
            data_schema=probatio.Schema(
                {probatio.Required(CONF_REPORT_PROBLEMS, default=reports): bool}
            ),
        )
