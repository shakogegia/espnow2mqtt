"""Adds the integration, and sets up a new bridge. The first bridge asks for its MQTT login."""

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
    ConfigSubentry,
    ConfigSubentryFlow,
    OptionsFlowWithReload,
    SubentryFlowResult,
    UnknownSubEntry,
)
from homeassistant.const import CONF_PASSWORD, CONF_PORT, CONF_URL, CONF_USERNAME
from homeassistant.core import callback
from homeassistant.helpers.device_registry import format_mac
from homeassistant.helpers.selector import (
    SerialPortSelector,
    TextSelector,
    TextSelectorConfig,
    TextSelectorType,
)
from homeassistant.helpers.service_info.mqtt import MqttServiceInfo
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo
import probatio

from .const import (
    CONF_REPORT_PROBLEMS,
    CONF_SSID,
    DOCS,
    DOMAIN,
    SUBENTRY_USB_BRIDGE,
)
from .esphome_bridge import HandoverError
from .esphome_builder import ESPHome, full_url
from .firmware import FirmwareError
from .handover import async_hand_over
from .improv import async_find_wifi_bridge
from .markdown import as_text
from .mqtt_login import (
    CONF_MQTT,
    Login,
    async_store_login,
    login_from_form,
    login_schema,
    shown_login,
    stored_login,
)
from .usb_bridge import async_find_bridge
from .usb_bridges import async_prepare_ports, usb_bridge_title
from .usb_switch import async_switch, bridge_to_switch
from .wifi_switch import Wifi, async_use_wifi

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
        self._login: Login | None = None  # what somebody typed here

    @staticmethod
    @callback
    def async_get_options_flow(config_entry: ConfigEntry) -> "Espnow2MqttOptionsFlow":
        """Return the options."""
        return Espnow2MqttOptionsFlow()

    @classmethod
    @callback
    def async_get_supported_subentry_types(
        cls, config_entry: ConfigEntry
    ) -> dict[str, type[ConfigSubentryFlow]]:
        """Return what can be added below the config entry."""
        return {SUBENTRY_USB_BRIDGE: UsbBridgeFlow}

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
            return self.async_abort(
                reason="mqtt_missing", description_placeholders={"guide": f"{DOCS}/start#mqtt"}
            )
        await self.async_set_unique_id(DOMAIN, raise_on_progress=False)
        # Home Assistant has a button for this on the integration's page. Without the button
        # (single_config_entry), it would not offer another bridge that it finds either.
        self._abort_if_unique_id_configured(
            error="add_wifi_bridge", description_placeholders={"guide": f"{DOCS}/flash"}
        )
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
        if not self.hass.config_entries.async_loaded_entries(mqtt.DOMAIN):
            self._error = HandoverError("mqtt_missing")
        elif (self._login or stored_login(self.hass)) is None or (
            self._error and self._error.key == "refused"
        ):
            # Nobody has typed a login yet, or the bridge can't connect with it
            return await self.async_step_login()
        elif user_input is not None:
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

    async def async_step_login(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Ask for the MQTT server and login that the bridge should use."""
        before = self._login or stored_login(self.hass)
        if user_input is not None:
            self._login = login_from_form(user_input, before)
            return await self.async_step_connect()
        error, self._error = self._error, None
        return self.async_show_form(
            step_id="login",
            data_schema=self.add_suggested_values_to_schema(login_schema(), shown_login(before)),
            errors={"base": error.key} if error else None,
            description_placeholders={
                **self.context["title_placeholders"],
                "detail": error.detail if error else "",
                "tls_guide": f"{DOCS}/install#tls",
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
                async_hand_over(
                    self.hass,
                    self.unique_id,
                    self._found,
                    self._login or stored_login(self.hass) or {},
                ),
                eager_start=False,
            )
        if not self._task.done():
            return self.async_show_progress(
                step_id="connect",
                progress_action="connect",
                description_placeholders=self._name_in_text(),
                progress_task=self._task,
            )
        task, self._task = self._task, None
        try:
            task.result()
        except HandoverError as err:
            if err.key == "own_login":
                # Its owner wrote the login into its YAML, so nobody knows if this one is right
                self._login = None
                return self.async_show_progress_done(next_step_id="finish")
            self._error = err
            return self.async_show_progress_done(next_step_id="bridge")
        except Exception:
            _LOGGER.exception("Can't set up the bridge")
            self._error = HandoverError("unknown")
            return self.async_show_progress_done(next_step_id="bridge")
        return self.async_show_progress_done(next_step_id="finish")

    async def async_step_finish(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Add the page, unless it is there from an earlier bridge. Keep the login that worked."""
        if self._login:
            async_store_login(self.hass, self._login)
        await self.async_set_unique_id(DOMAIN, raise_on_progress=False)
        self._abort_if_unique_id_configured(
            error="bridge_connected", description_placeholders=self._name_in_text()
        )
        for flow in self._others(SOURCE_MQTT):
            self.hass.config_entries.flow.async_abort(flow["flow_id"])
        return self.async_create_entry(
            title="ESP-NOW", data={CONF_MQTT: self._login} if self._login else {}
        )

    # The login for the next bridge

    async def async_step_reconfigure(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Change the MQTT login that the next bridge gets."""
        before = stored_login(self.hass)
        if user_input is not None:
            async_store_login(self.hass, login_from_form(user_input, before))
            return self.async_abort(reason="reconfigure_successful")
        return self.async_show_form(
            step_id="reconfigure",
            data_schema=self.add_suggested_values_to_schema(login_schema(), shown_login(before)),
            description_placeholders={"tls_guide": f"{DOCS}/install#tls"},
        )

    def _name_in_text(self) -> dict[str, str]:
        # Anything in the network can say that it is a bridge, with any name
        return {"name": as_text(self.context["title_placeholders"]["name"])}

    def _others(self, source: str) -> list[Any]:
        return [
            flow
            for flow in self._async_in_progress(include_uninitialized=True)
            if flow["context"]["source"] == source
        ]


class UsbBridgeFlow(ConfigSubentryFlow):
    """Adds a bridge on a USB cable, moves it to another port, or lets it use Wi-Fi instead."""

    def __init__(self) -> None:
        """Start without a bridge on Wi-Fi."""
        self._port = ""
        self._wifi: ConfigEntry | None = None
        self._task: asyncio.Task[str] | None = None
        self._error: HandoverError | None = None
        self._network = ""
        self._title = ""
        self._leaving: asyncio.Task[None] | None = None
        self._login: Login | None = None  # what somebody typed here

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> SubentryFlowResult:
        """Ask for the port."""
        return await self._async_step("user", user_input)

    async def async_step_reconfigure(
        self, user_input: dict[str, Any] | None = None
    ) -> SubentryFlowResult:
        """Ask what should change."""
        return self.async_show_menu(step_id="reconfigure", menu_options=["port", "wifi"])

    async def async_step_port(self, user_input: dict[str, Any] | None = None) -> SubentryFlowResult:
        """Ask for another port."""
        return await self._async_step("port", user_input)

    async def _async_step(self, step: str, user_input: dict[str, Any] | None) -> SubentryFlowResult:
        entry = self._get_entry()
        moved = self._get_reconfigure_subentry() if step == "port" else None
        if not await async_prepare_ports(self.hass):
            return self.async_abort(reason="no_ports")
        error = None
        if user_input is not None:
            port = user_input[CONF_PORT]
            used = {s.data[CONF_PORT]: s for s in entry.subentries.values()}
            if moved and used.get(port) is moved:
                return self.async_abort(reason="same_port")
            if port in used:
                return self.async_abort(reason="already_configured")
            try:
                bridge = await async_find_bridge(self.hass, port)
            except HandoverError as err:
                error = err
            else:
                return self._async_finish(entry, moved, port, bridge["mac"])
            if not moved and error.key == "no_bridge":
                try:
                    if mac_end := await async_find_wifi_bridge(self.hass, port):
                        self._wifi = bridge_to_switch(self.hass, mac_end)
                        self._port = port
                        return await self.async_step_switch()
                except HandoverError as err:
                    error = err
        return self.async_show_form(
            step_id=step,
            data_schema=self.add_suggested_values_to_schema(
                probatio.Schema({probatio.Required(CONF_PORT): SerialPortSelector()}),
                user_input or (moved.data if moved else None),
            ),
            errors={CONF_PORT: error.key} if error else None,
            description_placeholders={"detail": error.detail if error else ""},
        )

    async def async_step_switch(
        self, user_input: dict[str, Any] | None = None
    ) -> SubentryFlowResult:
        """Ask if the bridge on this port should use the cable instead of Wi-Fi."""
        if user_input is not None:
            return await self.async_step_switching()
        error, self._error = self._error, None
        return self.async_show_form(
            step_id="switch",
            errors={"base": error.key} if error else None,
            description_placeholders={
                "name": as_text(self._wifi.title),
                "detail": as_text(error.detail) if error else "",
            },
        )

    async def async_step_switching(
        self, user_input: dict[str, Any] | None = None
    ) -> SubentryFlowResult:
        """Wait until the bridge answers over the cable, which takes a minute or two."""
        if self._task is None:
            self._task = self.hass.async_create_task(
                async_switch(self.hass, self._wifi, self._port), eager_start=False
            )
        if not self._task.done():
            return self.async_show_progress(
                step_id="switching",
                progress_action="switching",
                description_placeholders={"name": as_text(self._wifi.title)},
                progress_task=self._task,
            )
        try:
            self._task.result()
        except HandoverError as err:
            self._task = None
            self._error = err
            return self.async_show_progress_done(next_step_id="switch")
        except Exception:
            _LOGGER.exception("Can't switch the bridge to its cable")
            self._task = None
            self._error = HandoverError("unknown")
            return self.async_show_progress_done(next_step_id="switch")
        return self.async_show_progress_done(next_step_id="switched")

    async def async_step_switched(
        self, user_input: dict[str, Any] | None = None
    ) -> SubentryFlowResult:
        """Add the bridge. A repair asks its owner to remove what ESPHome's integration has of it."""
        mac = self._task.result()
        return self._async_finish(self._get_entry(), None, self._port, mac, self._wifi.title)

    async def async_step_wifi(self, user_input: dict[str, Any] | None = None) -> SubentryFlowResult:
        """Ask for the Wi-Fi that the bridge should use instead of its cable."""
        error, self._error = self._error, None
        try:
            subentry = self._get_reconfigure_subentry()
        except UnknownSubEntry:
            return await self.async_step_joined()  # with an earlier try
        self._title = as_text(subentry.title)
        login = self._login or stored_login(self.hass)
        if login is None or (error and error.key == "no_mqtt"):
            # Nobody has typed a login for bridges on Wi-Fi yet, or it didn't work
            self._error = error
            return await self.async_step_login()
        if user_input is not None:
            self._network = user_input[CONF_SSID]
            wifi = Wifi(self._network, user_input.get(CONF_PASSWORD, ""))
            if wifi.is_valid:
                self._leaving = self._async_leave(subentry, wifi, login)
                return await self.async_step_joining()
            error = HandoverError("invalid_wifi")
        password = TextSelector(TextSelectorConfig(type=TextSelectorType.PASSWORD))
        return self.async_show_form(
            step_id="wifi",
            data_schema=self.add_suggested_values_to_schema(
                probatio.Schema(
                    {
                        probatio.Required(CONF_SSID): TextSelector(),
                        probatio.Optional(CONF_PASSWORD): password,
                    }
                ),
                # Not the password, which nobody should see again
                {CONF_SSID: self._network},
            ),
            errors={"base": error.key} if error else None,
            description_placeholders={
                "name": self._title,
                "detail": as_text(error.detail) if error else "",
            },
        )

    async def async_step_login(
        self, user_input: dict[str, Any] | None = None
    ) -> SubentryFlowResult:
        """Ask for the MQTT server and login that the bridge should use on Wi-Fi."""
        before = self._login or stored_login(self.hass)
        if user_input is not None:
            self._login = login_from_form(user_input, before)
            return await self.async_step_wifi()
        error, self._error = self._error, None
        return self.async_show_form(
            step_id="login",
            data_schema=self.add_suggested_values_to_schema(login_schema(), shown_login(before)),
            errors={"base": error.key} if error else None,
            description_placeholders={
                "name": self._title,
                "detail": as_text(error.detail) if error else "",
                "tls_guide": f"{DOCS}/install#tls",
            },
        )

    async def async_step_joining(
        self, user_input: dict[str, Any] | None = None
    ) -> SubentryFlowResult:
        """Wait until the bridge is on MQTT over Wi-Fi, which takes a few minutes."""
        if not self._leaving.done():
            return self.async_show_progress(
                step_id="joining",
                progress_action="joining",
                description_placeholders={"name": self._title},
                progress_task=self._leaving,
            )
        try:
            self._leaving.result()
        except HandoverError as err:
            self._error = err
            return self.async_show_progress_done(next_step_id="wifi")
        except Exception:
            _LOGGER.exception("Can't switch the bridge to Wi-Fi")
            self._error = HandoverError("unknown")
            return self.async_show_progress_done(next_step_id="wifi")
        return self.async_show_progress_done(next_step_id="joined")

    async def async_step_joined(
        self, user_input: dict[str, Any] | None = None
    ) -> SubentryFlowResult:
        """Say that it worked. The bridge has no subentry any more."""
        return self.async_abort(reason="uses_wifi")

    @callback
    def _async_leave(
        self, subentry: ConfigSubentry, wifi: Wifi, login: Login
    ) -> asyncio.Task[None]:
        entry = self._get_entry()
        hub = entry.runtime_data
        # It goes on when somebody closes the dialog, or the bridge would be in between
        switch = entry.async_create_background_task(
            self.hass,
            async_use_wifi(
                self.hass,
                hub.usb,
                subentry,
                wifi,
                login,
                lambda: hub.is_online(subentry.unique_id),
                lambda percent: self.async_update_progress(percent / 100),
            ),
            "espnow2mqtt switch to Wi-Fi",
            eager_start=False,
        )
        return self.hass.async_create_task(_async_wait_for(switch), eager_start=False)

    @callback
    def _async_finish(
        self,
        entry: ConfigEntry,
        moved: ConfigSubentry | None,
        port: str,
        mac: str,
        title: str | None = None,
    ) -> SubentryFlowResult:
        data = {CONF_PORT: port}
        known = next((s for s in entry.subentries.values() if s.unique_id == mac), None)
        if known and known is not moved:
            if moved:
                return self.async_abort(reason="already_configured")
            # The same bridge in another connector, or with another name for its port
            moved = known
        if moved:
            return self.async_update_and_abort(
                entry, moved, unique_id=mac, data_updates=data, reason="moved"
            )
        title = title or usb_bridge_title(mac)
        return self.async_create_entry(title=title, data=data, unique_id=mac)


async def _async_wait_for(task: asyncio.Task[None]) -> None:
    """Wait for a task without cancelling it."""
    await asyncio.shield(task)


class Espnow2MqttOptionsFlow(OptionsFlowWithReload):
    """Turns off the messages about problems, and says where ESPHome is."""

    async def async_step_init(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Show the options."""
        errors: dict[str, str] = {}
        if user_input is not None:
            data = {CONF_REPORT_PROBLEMS: user_input[CONF_REPORT_PROBLEMS]}
            try:
                data |= await self._async_check_esphome(user_input)
            except ValueError:
                errors[CONF_URL] = "invalid_address"
            except FirmwareError as err:
                in_login = err.key in ("esphome_needs_login", "esphome_login_refused")
                errors[CONF_PASSWORD if in_login else CONF_URL] = err.key
            else:
                return self.async_create_entry(data=data)
        password = TextSelector(TextSelectorConfig(type=TextSelectorType.PASSWORD))
        shown = {CONF_REPORT_PROBLEMS: True, **(user_input or self.config_entry.options)}
        # Whoever opens this has no need to see it
        shown.pop(CONF_PASSWORD, None)
        return self.async_show_form(
            step_id="init",
            data_schema=self.add_suggested_values_to_schema(
                probatio.Schema(
                    {
                        probatio.Required(CONF_REPORT_PROBLEMS): bool,
                        probatio.Optional(CONF_URL): TextSelector(),
                        probatio.Optional(CONF_USERNAME): TextSelector(),
                        probatio.Optional(CONF_PASSWORD): password,
                    }
                ),
                shown,
            ),
            errors=errors,
            description_placeholders={"example": "http://192.0.2.10:6052"},
        )

    async def _async_check_esphome(self, user_input: dict[str, Any]) -> dict[str, str]:
        """Return the options for an ESPHome that answered."""
        if not (address := user_input.get(CONF_URL, "").strip()):
            return {}
        esphome = {CONF_URL: full_url(address)}
        if username := user_input.get(CONF_USERNAME, "").strip():
            esphome[CONF_USERNAME] = username
            before = self.config_entry.options
            password = user_input.get(CONF_PASSWORD, "")
            # The form doesn't have the old password. Another address must not get it.
            if not password and all(before.get(key) == value for key, value in esphome.items()):
                password = before.get(CONF_PASSWORD, "")
            esphome[CONF_PASSWORD] = password
        if all(self.config_entry.options.get(key) == value for key, value in esphome.items()):
            return esphome  # a computer that is off doesn't keep anybody from changing the rest
        await ESPHome(
            self.hass, esphome[CONF_URL], username, esphome.get(CONF_PASSWORD, "")
        ).async_connect()
        return esphome
