"""Gives a new bridge the MQTT server and login of Home Assistant.

The bridge is an ESPHome device. ESPHome's integration connects to it and sets its encryption
key, and then the bridge accepts the login through its action connect_mqtt.
"""

import asyncio
from collections.abc import Collection, Mapping
import ipaddress
import socket
from typing import Any

from homeassistant.components import mqtt
from homeassistant.components.update import DOMAIN as UPDATE_DOMAIN
from homeassistant.config_entries import (
    SOURCE_IGNORE,
    SOURCE_REAUTH,
    SOURCE_ZEROCONF,
    ConfigEntry,
)
from homeassistant.const import CONF_HOST, CONF_PASSWORD, CONF_PORT, CONF_USERNAME
from homeassistant.core import HomeAssistant, callback
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import entity_registry as er
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo

ESPHOME = "esphome"
PROJECT = "shakogegia.espnow2mqtt"
ACTION = "connect_mqtt"
NOISE_KEY = "noise_psk"
UNREACHABLE = "Can't reach"  # how the bridge says so, in mqtt_login.cpp

# What the MQTT integration calls them. The files are for certificates that something else renews.
CERTIFICATES = ("certificate", "certificate_file", "client_cert", "client_cert_file")

CONNECT_TIMEOUT = 45  # seconds, with the reconnect after ESPHome sets the key
ANSWER_TIMEOUT = 30  # seconds. The bridge answers within 20.
POLL = 0.5  # seconds


class HandoverError(HomeAssistantError):
    """What went wrong. The key is one of the errors in translations."""

    def __init__(self, key: str, detail: str = "") -> None:
        """Keep the bridge's own words, if there are any."""
        super().__init__(detail or key)
        self.key = key
        self.detail = detail


def _broker(hass: HomeAssistant) -> Mapping[str, Any]:
    if entries := hass.config_entries.async_loaded_entries(mqtt.DOMAIN):
        return entries[0].data
    raise HandoverError("mqtt_missing")


def broker_for_bridge(hass: HomeAssistant) -> dict[str, Any]:
    """Return the server and login of the MQTT integration, as the bridge can use them."""
    data = _broker(hass)
    if any(data.get(key) for key in CERTIFICATES) or data.get("transport") == "websockets":
        raise HandoverError("mqtt_unsupported")
    host = data[mqtt.CONF_BROKER]
    return {
        # Without a host the bridge uses the address that Home Assistant connects from
        "host": "" if _is_only_for_home_assistant(host) else host,
        "port": int(data.get(CONF_PORT, mqtt.DEFAULT_PORT)),
        "username": data.get(CONF_USERNAME) or "",
        "password": data.get(CONF_PASSWORD) or "",
    }


def _is_only_for_home_assistant(host: str) -> bool:
    """Return if the name means something else, or nothing, on another computer."""
    try:
        return ipaddress.ip_address(host.strip("[]")).is_loopback
    except ValueError:
        # Names of add-ons and containers have no dot, such as core-mosquitto
        return "." not in host or host.endswith((".local.hass.io", ".localhost"))


async def _async_broker_address(hass: HomeAssistant) -> str | None:
    """Return the address behind the broker's name, unless it is this computer."""
    try:
        found = await hass.loop.getaddrinfo(
            _broker(hass)[mqtt.CONF_BROKER], None, family=socket.AF_INET, type=socket.SOCK_STREAM
        )
    except (OSError, UnicodeError):
        return None
    address = found[0][4][0]
    return None if ipaddress.ip_address(address).is_loopback else address


async def async_give_login(
    hass: HomeAssistant, entry: ConfigEntry, login: dict[str, Any], *, may_reload: bool = False
) -> None:
    """Let the bridge connect with what broker_for_bridge returned. Raises HandoverError."""
    try:
        await async_call_bridge(hass, entry, ACTION, login, may_reload=may_reload)
    except HandoverError as err:
        if login["host"] or not err.detail.startswith(UNREACHABLE):
            raise
        # A short name can also be another computer at home, such as nas
        if (address := await _async_broker_address(hass)) is None:
            raise
        try:
            await async_call_bridge(hass, entry, ACTION, {**login, "host": address})
        except HandoverError as second:
            # Nothing there either, such as the inner address of an add-on
            raise err if second.detail.startswith(UNREACHABLE) else second from None


async def async_hand_over(hass: HomeAssistant, mac: str, found: ZeroconfServiceInfo) -> None:
    """Connect the bridge to MQTT. Raises HandoverError, and can then run again."""
    login = broker_for_bridge(hass)
    entry = await _async_esphome_entry(hass, mac, found)
    await async_give_login(hass, entry, login, may_reload=True)


@callback
def _bridges(hass: HomeAssistant) -> list[ConfigEntry]:
    """Return the bridges in ESPHome's integration."""
    found = []
    for entry in hass.config_entries.async_loaded_entries(ESPHOME):
        data = getattr(entry, "runtime_data", None)
        project = getattr(getattr(data, "device_info", None), "project_name", "")
        if (project or "").startswith(PROJECT):
            found.append(entry)
    return found


def _with_mac(entries: list[ConfigEntry], mac: str | None) -> ConfigEntry | None:
    return next((e for e in entries if (e.unique_id or "").replace(":", "") == mac), None)


@callback
def leftover_entry(hass: HomeAssistant, mac: str) -> ConfigEntry | None:
    """Return the entry in ESPHome's integration with this MAC address, if it can't reach it."""
    entries = hass.config_entries.async_entries(
        ESPHOME, include_ignore=False, include_disabled=False
    )
    entry = _with_mac(entries, mac)
    data = getattr(entry, "runtime_data", None)
    return None if getattr(data, "available", False) else entry


@callback
def is_in_esphome(hass: HomeAssistant, mac: str) -> bool:
    """Return if ESPHome's integration has something with this MAC address, or ignores it."""
    return _with_mac(hass.config_entries.async_entries(ESPHOME), mac) is not None


@callback
def wifi_bridge(hass: HomeAssistant, mac_end: str) -> ConfigEntry | None:
    """Return the bridge in ESPHome's integration whose MAC address ends like this."""
    return next(
        (e for e in _bridges(hass) if (e.unique_id or "").replace(":", "").endswith(mac_end)), None
    )


@callback
def bridges_with_action(
    hass: HomeAssistant, name: str, macs: Collection[str] = ()
) -> list[ConfigEntry]:
    """Return the bridges in ESPHome's integration that have this action.

    One with its own YAML has another project, so it counts only if its address is in macs.
    """
    entries = {entry.entry_id: entry for entry in _bridges(hass)}
    for mac in macs:
        if entry := _with_mac(hass.config_entries.async_loaded_entries(ESPHOME), mac):
            entries[entry.entry_id] = entry
    return [e for e in entries.values() if _action(getattr(e, "runtime_data", None), name)]


@callback
def bridge_with_action(hass: HomeAssistant, mac: str | None, name: str) -> ConfigEntry | None:
    """Return the bridge with this MAC address, if it has the action.

    It can have its own YAML, so its project doesn't matter.
    """
    entry = _with_mac(hass.config_entries.async_loaded_entries(ESPHOME), mac)
    return entry if entry and _action(getattr(entry, "runtime_data", None), name) else None


@callback
def update_of_bridge(hass: HomeAssistant, mac: str | None) -> str | None:
    """Return the entity for the bridge's own firmware, which a bridge from the browser has."""
    if (entry := _with_mac(_bridges(hass), mac)) is None:
        return None
    for entity in er.async_entries_for_config_entry(er.async_get(hass), entry.entry_id):
        # ESPHome's dashboard adds one, too, for a bridge that it built. Its id is only the address.
        if entity.domain == UPDATE_DOMAIN and entity.unique_id != entry.unique_id:
            return entity.entity_id
    return None


def _action(data: Any, name: str) -> Any | None:
    services = getattr(data, "services", None) or {}
    return next((a for a in services.values() if a.name == name), None)


async def async_call_bridge(
    hass: HomeAssistant,
    entry: ConfigEntry,
    name: str,
    values: dict[str, Any],
    *,
    may_reload: bool = False,
    has_answer: bool = False,
) -> bytes:
    """Run an action of the bridge, only over an encrypted connection. Raises HandoverError.

    With has_answer, this returns the JSON that the action answers with.

    Not through Home Assistant's own action, because everyone could then see the secrets in its
    events.
    """
    client, action = await _async_action(hass, entry, name, may_reload)
    # Only here, because ESPHome's integration installs it
    from aioesphomeapi import APIConnectionError  # noqa: PLC0415

    try:
        answer = await client.execute_service(
            action, values, return_response=has_answer, timeout=ANSWER_TIMEOUT
        )
    except (APIConnectionError, TimeoutError) as err:
        raise HandoverError("no_answer") from err
    if not answer.success:
        raise HandoverError("refused", answer.error_message)
    return answer.response_data if has_answer else b""


async def _async_esphome_entry(
    hass: HomeAssistant, mac: str, found: ZeroconfServiceInfo
) -> ConfigEntry:
    """Return the bridge's entry in ESPHome's integration, and add it if there is none."""
    entries = hass.config_entries
    entry = entries.async_entry_for_domain_unique_id(ESPHOME, mac)
    if entry and entry.source == SOURCE_IGNORE:
        # ESPHome refuses an ignored device, and now somebody wants it
        await entries.async_remove(entry.entry_id)
    elif entry:
        if entry.data.get(NOISE_KEY) and _has_no_key(found):
            await _async_forget_key(hass, entry, found)
        return entry

    # ESPHome finds the bridge, too, and its flow waits for a click. That flow may be from before a
    # new installation and still want the old key, so start again with what is there now.
    for flow in entries.flow.async_progress_by_handler(ESPHOME):
        if flow["context"].get("unique_id") == mac:
            entries.flow.async_abort(flow["flow_id"])
    result = await entries.flow.async_init(
        ESPHOME, context={"source": SOURCE_ZEROCONF}, data=found
    )
    # At any other step it asks for a key that only the owner of the bridge's YAML has
    if result.get("step_id") != "discovery_confirm":
        raise HandoverError("esphome_failed")
    result = await entries.flow.async_configure(result["flow_id"], {})
    if result["type"] is not FlowResultType.CREATE_ENTRY:
        raise HandoverError("esphome_failed")
    return result["result"]


def _has_no_key(found: ZeroconfServiceInfo) -> bool:
    """Return if the bridge waits for a key, such as after a new installation."""
    properties = found.properties
    return "api_encryption_supported" in properties and "api_encryption" not in properties


async def _async_forget_key(
    hass: HomeAssistant, entry: ConfigEntry, found: ZeroconfServiceInfo
) -> None:
    """Let ESPHome connect without the key that the bridge had before, and set a new one."""
    data = {key: value for key, value in entry.data.items() if key != NOISE_KEY}
    if found.port:
        data |= {CONF_HOST: found.host, CONF_PORT: found.port}
    hass.config_entries.async_update_entry(entry, data=data)
    # ESPHome has asked for the right key by now, and has stopped to connect
    for flow in list(entry.async_get_active_flows(hass, {SOURCE_REAUTH})):
        hass.config_entries.flow.async_abort(flow["flow_id"])
    await hass.config_entries.async_reload(entry.entry_id)


async def _async_action(
    hass: HomeAssistant, entry: ConfigEntry, name: str, may_reload: bool
) -> tuple[Any, Any]:
    """Wait for the encrypted connection, and return the client and the action."""
    reloaded = False
    try:
        async with asyncio.timeout(CONNECT_TIMEOUT):
            while True:
                data = getattr(entry, "runtime_data", None)
                if data and data.available:
                    if data.client.noise_psk and data.services:
                        break
                    if may_reload and entry.data.get(NOISE_KEY) and not reloaded:
                        # ESPHome has set the key, but is still connected without it
                        reloaded = True
                        await hass.config_entries.async_reload(entry.entry_id)
                await asyncio.sleep(POLL)
    except TimeoutError as err:
        raise HandoverError("no_connection") from err
    if action := _action(data, name):
        return data.client, action
    raise HandoverError("own_login")
