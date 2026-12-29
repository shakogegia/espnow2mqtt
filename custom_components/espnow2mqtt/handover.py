"""Gives a new bridge the MQTT server and login that its owner typed.

The bridge is an ESPHome device. ESPHome's integration connects to it and sets its encryption
key, and makes an action in Home Assistant for each action of the bridge. The login goes through
one of those, sealed for the bridge: see esphome_bridge.py.
"""

import asyncio
from collections.abc import Mapping
import ipaddress
import socket
from typing import Any

from homeassistant.components import mqtt
from homeassistant.config_entries import SOURCE_IGNORE, SOURCE_REAUTH, SOURCE_ZEROCONF
from homeassistant.const import CONF_HOST, CONF_PASSWORD, CONF_PORT, CONF_USERNAME
from homeassistant.core import HomeAssistant
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo

from .esphome_bridge import (
    CONNECT_TIMEOUT,
    ESPHOME,
    HandoverError,
    async_send_secret,
    is_reachable,
    name_from_network,
)
from .mqtt_login import DEFAULT_PORT
from .sealed import MQTT_LOGIN, mqtt_login_secret

ACTION = "connect_mqtt_sealed"
PLAIN_ACTION = "connect_mqtt"  # all that a bridge before version 0.48.0 has
UNREACHABLE = "Can't reach"  # how the bridge says so, in mqtt_login.cpp

POLL = 0.5  # seconds
SETTLE = 3.0  # seconds. ESPHome shows the entities of a bridge a moment before its actions


def login_for_bridge(login: Mapping[str, Any]) -> dict[str, Any]:
    """Return the server and login that somebody typed, as the bridge can use them."""
    host = login.get(CONF_HOST, "")
    return {
        # Without a host the bridge uses the address that Home Assistant connects from
        "host": "" if _is_only_for_home_assistant(host) else host,
        "port": int(login.get(CONF_PORT, DEFAULT_PORT)),
        "username": login.get(CONF_USERNAME) or "",
        "password": login.get(CONF_PASSWORD) or "",
    }


def _is_only_for_home_assistant(host: str) -> bool:
    """Return if the name means something else, or nothing, on another computer."""
    try:
        return ipaddress.ip_address(host.strip("[]")).is_loopback
    except ValueError:
        # Names of add-ons and containers have no dot, such as core-mosquitto
        return "." not in host or host.endswith((".local.hass.io", ".localhost"))


async def _async_broker_address(hass: HomeAssistant, host: str) -> str | None:
    """Return the address behind the broker's name, unless it is this computer."""
    if not host:
        return None
    try:
        found = await hass.loop.getaddrinfo(
            host, None, family=socket.AF_INET, type=socket.SOCK_STREAM
        )
    except OSError, UnicodeError:
        return None
    address = found[0][4][0]
    return None if ipaddress.ip_address(address).is_loopback else address


async def _async_send(
    hass: HomeAssistant, name: str, login: Mapping[str, Any], wait: float = 0
) -> None:
    secret = mqtt_login_secret(login["host"], login["port"], login["username"], login["password"])
    await async_send_secret(hass, name, ACTION, MQTT_LOGIN, secret, wait=wait)


async def async_give_login(
    hass: HomeAssistant, name: str, login: Mapping[str, Any], *, wait: float = 0
) -> None:
    """Let the bridge whose actions start like this connect with the login that somebody typed.

    Raises HandoverError.
    """
    for_bridge = login_for_bridge(login)
    try:
        await _async_send(hass, name, for_bridge, wait)
    except HandoverError as err:
        if for_bridge["host"] or not err.detail.startswith(UNREACHABLE):
            raise
        # A short name can also be another computer at home, such as nas
        if (address := await _async_broker_address(hass, login.get(CONF_HOST, ""))) is None:
            raise
        try:
            await _async_send(hass, name, {**for_bridge, "host": address})
        except HandoverError as second:
            # Nothing there either, such as the inner address of an add-on
            raise err if second.detail.startswith(UNREACHABLE) else second from None


async def async_hand_over(
    hass: HomeAssistant, mac: str, found: ZeroconfServiceInfo, login: Mapping[str, Any]
) -> None:
    """Connect the bridge to MQTT. Raises HandoverError, and can then run again."""
    if not hass.config_entries.async_loaded_entries(mqtt.DOMAIN):
        raise HandoverError("mqtt_missing")  # or nothing here would hear of the bridge
    await _async_add_to_esphome(hass, mac, found)
    name = name_from_network(found)
    await _async_wait_for_action(hass, mac, name)
    await async_give_login(hass, name, login, wait=CONNECT_TIMEOUT)


async def _async_add_to_esphome(hass: HomeAssistant, mac: str, found: ZeroconfServiceInfo) -> None:
    """Let ESPHome's integration add the bridge, if it doesn't have it."""
    entries = hass.config_entries
    if entry := entries.async_entry_for_domain_unique_id(ESPHOME, mac):
        if entry.source == SOURCE_IGNORE:
            # ESPHome refuses an ignored device, and only its owner can change that
            raise HandoverError("esphome_ignores")
        return

    # ESPHome finds the bridge, too, and its flow waits for a click. That flow may be from before a
    # new installation and still want the old key, so start again with what is there now.
    for flow in entries.flow.async_progress_by_handler(ESPHOME):
        if flow["context"].get("unique_id") == mac:
            entries.flow.async_abort(flow["flow_id"])
    result = await entries.flow.async_init(ESPHOME, context={"source": SOURCE_ZEROCONF}, data=found)
    # At any other step it asks for a key that only the owner of the bridge's YAML has
    if result.get("step_id") != "discovery_confirm":
        raise HandoverError("esphome_failed")
    result = await entries.flow.async_configure(result["flow_id"], {})
    if result["type"] is not FlowResultType.CREATE_ENTRY:
        raise HandoverError("esphome_failed")


async def _async_wait_for_action(hass: HomeAssistant, mac: str, name: str) -> None:
    """Wait until ESPHome's integration has the bridge's action for the login. Raises HandoverError."""

    def has(action: str) -> bool:
        return hass.services.has_service(ESPHOME, f"{name}_{action}")

    entry = hass.config_entries.async_entry_for_domain_unique_id(ESPHOME, mac)
    settled: float | None = None
    try:
        async with asyncio.timeout(CONNECT_TIMEOUT):
            while not has(ACTION):
                if entry and any(entry.async_get_active_flows(hass, {SOURCE_REAUTH})):
                    # Such as for the key from before a new installation, which the bridge lost
                    raise HandoverError("esphome_asks")
                if entry and is_reachable(hass, entry):
                    if settled is None:
                        settled = hass.loop.time() + SETTLE
                    elif hass.loop.time() >= settled:
                        raise HandoverError("bridge_too_old" if has(PLAIN_ACTION) else "own_login")
                await asyncio.sleep(POLL)
    except TimeoutError as err:
        raise HandoverError("no_connection") from err
