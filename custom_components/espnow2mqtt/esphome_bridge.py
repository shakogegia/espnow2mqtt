"""Talks to a bridge on Wi-Fi through ESPHome's integration, in the way that is open to everybody.

ESPHome's integration makes an action in Home Assistant for each action of the bridge, such as
esphome.espnow2mqtt_0d0e0f_set_led. This runs those. It takes nothing out of ESPHome's integration
and changes nothing there.

Everything in Home Assistant sees with which values an action runs, so a secret goes sealed for the
bridge alone: see sealed.py.
"""

import asyncio
from collections.abc import Callable, Mapping
import re
from typing import Any

from homeassistant.components.update import DOMAIN as UPDATE_DOMAIN
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import STATE_UNAVAILABLE
from homeassistant.core import HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError, ServiceNotFound
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo
from homeassistant.util.hass_dict import HassKey
import probatio

from .const import DOMAIN
from .sealed import seal

ESPHOME = "esphome"
# Where somebody changes or removes what ESPHome's integration has. Nothing here does that.
ESPHOME_ENTRIES = "homeassistant://config/integrations/integration/esphome"
SEAL_KEY = "seal_key"
# What ESPHome's integration says about a board with the firmware from the browser
MAKER, MODEL = "shakogegia", "espnow2mqtt"
TIMEOUT_KEY = "action_call_timeout"  # of ESPHome's error for an action without an answer
OTHER_VALUES = "The firmware of this bridge has another form of this action. Update the bridge"

CONNECT_TIMEOUT = 45.0  # seconds, with the reconnect after ESPHome sets the key
RETRY_AFTER = (0.5, 1, 2, 4, 8)  # seconds, and then the last one again

MAC = re.compile(r"[0-9a-f]{12}")

# How the actions of a bridge start, to its MAC address, for those that said it with a key
NAMES: HassKey[dict[str, str]] = HassKey(f"{DOMAIN}_names_in_esphome")
LOCKS: HassKey[dict[str, asyncio.Lock]] = HassKey(f"{DOMAIN}_esphome_locks")


class HandoverError(HomeAssistantError):
    """What went wrong. The key is one of the errors in translations."""

    def __init__(self, key: str, detail: str = "") -> None:
        """Keep the bridge's own words, if there are any."""
        super().__init__(detail or key)
        self.key = key
        self.detail = detail


def name_from_network(found: ZeroconfServiceInfo) -> str:
    """Return how the actions of the bridge start that the network shows."""
    return _as_in_actions(found.name.split(".")[0])


def _as_in_actions(name: str) -> str:
    return name.replace("-", "_")


@callback
def names_with_action(hass: HomeAssistant, action: str) -> list[str]:
    """Return how the actions start of everything in ESPHome's integration that has this one."""
    end = f"_{action}"
    return sorted(
        name.removesuffix(end)
        for name in hass.services.async_services_for_domain(ESPHOME)
        if name.endswith(end)
    )


@callback
def name_with_action(hass: HomeAssistant, mac: str | None, action: str) -> str | None:
    """Return how the actions of the bridge with this MAC address start, if it has this one.

    The firmware from the browser has the end of the address in its name. A bridge with its own
    YAML has any name, and says which one it is when it gives out a key for a secret.
    """
    if not mac:
        return None
    known = hass.data.get(NAMES, {})
    for name in (f"{MODEL}_{mac[-6:]}", *(n for n, m in known.items() if m == mac)):
        if hass.services.has_service(ESPHOME, f"{name}_{action}"):
            return name
    return None


async def async_call_bridge(
    hass: HomeAssistant,
    name: str,
    action: str,
    values: Mapping[str, Any],
    *,
    wait: float = 0,
    has_answer: bool = False,
) -> dict[str, Any]:
    """Run an action of the bridge whose actions start like this. Raises HandoverError.

    "wait" is for how many seconds a bridge may still be on its way, such as one that ESPHome's
    integration has just added. With has_answer, this returns what the action answers with.
    """
    waits = iter(RETRY_AFTER)
    pause = RETRY_AFTER[0]
    deadline = hass.loop.time() + wait
    while True:
        try:
            answer = await hass.services.async_call(
                ESPHOME, f"{name}_{action}", dict(values), blocking=True, return_response=has_answer
            )
        except ServiceNotFound as err:
            problem: HomeAssistantError = err  # ESPHome hasn't asked the bridge for its actions yet
        except probatio.Invalid as err:
            # Another firmware, whose action has other values
            raise HandoverError("refused", OTHER_VALUES) from err
        except HomeAssistantError as err:
            if err.translation_key == TIMEOUT_KEY:
                raise HandoverError("no_answer") from err
            if err.__cause__ is None:
                # The bridge said no, and ESPHome passes on its words
                detail = (err.translation_placeholders or {}).get("error") or str(err)
                raise HandoverError("refused", detail) from err
            problem = err  # ESPHome has no connection to the bridge
        else:
            return dict(answer or {})
        pause = next(waits, pause)
        if hass.loop.time() + pause > deadline:
            raise HandoverError("no_connection") from problem
        await asyncio.sleep(pause)


@callback
def mac_of(hass: HomeAssistant, name: str) -> str | None:
    """Return the MAC address of the bridge whose actions start like this, once it has said it."""
    return hass.data.get(NAMES, {}).get(name)


async def async_send_secret(
    hass: HomeAssistant,
    name: str,
    action: str,
    purpose: str,
    secret: bytes,
    *,
    wait: float = 0,
    is_wanted: Callable[[str], bool] | None = None,
) -> str:
    """Give a secret to the bridge, sealed for it alone. Returns its MAC address. Raises HandoverError.

    With is_wanted, the secret goes only to a bridge with a MAC address for which that says yes.
    """
    # The bridge keeps one key at a time, so one secret after the other
    async with hass.data.setdefault(LOCKS, {}).setdefault(name, asyncio.Lock()):
        answer = await async_call_bridge(hass, name, SEAL_KEY, {}, wait=wait, has_answer=True)
        mac = answer.get("mac")
        if not isinstance(mac, str) or not MAC.fullmatch(mac):
            raise HandoverError("no_answer")
        hass.data.setdefault(NAMES, {})[name] = mac
        if is_wanted and not is_wanted(mac):
            raise HandoverError("not_wanted")
        try:
            sealed = seal(answer.get("key", ""), purpose, secret)
        except ValueError as err:
            raise HandoverError("no_answer") from err
        await async_call_bridge(hass, name, action, {"sealed": sealed})
    return mac


@callback
def _entry(hass: HomeAssistant, mac: str | None, **kinds: bool) -> ConfigEntry | None:
    """Return the entry of ESPHome's integration for the board with this MAC address."""
    entries = hass.config_entries.async_entries(ESPHOME, **kinds)
    return next((e for e in entries if (e.unique_id or "").replace(":", "") == mac), None)


@callback
def wifi_bridge(hass: HomeAssistant, mac_end: str) -> ConfigEntry | None:
    """Return the entry of ESPHome's integration for the board whose MAC address ends like this."""
    entries = hass.config_entries.async_entries(
        ESPHOME, include_ignore=False, include_disabled=False
    )
    return next(
        (e for e in entries if (e.unique_id or "").replace(":", "").endswith(mac_end)), None
    )


@callback
def is_in_esphome(hass: HomeAssistant, mac: str) -> bool:
    """Return if ESPHome's integration has something with this MAC address, or ignores it."""
    return _entry(hass, mac) is not None


@callback
def is_reachable(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    """Return if ESPHome's integration reaches the board of this entry, as its entities show."""
    entities = er.async_entries_for_config_entry(er.async_get(hass), entry.entry_id)
    states = [state for entity in entities if (state := hass.states.get(entity.entity_id))]
    return any(state.state != STATE_UNAVAILABLE for state in states)


@callback
def leftover_entry(hass: HomeAssistant, mac: str) -> ConfigEntry | None:
    """Return the entry in ESPHome's integration with this MAC address, if it can't reach it."""
    entry = _entry(hass, mac, include_ignore=False, include_disabled=False)
    return None if entry is None or is_reachable(hass, entry) else entry


@callback
def update_of_bridge(hass: HomeAssistant, mac: str | None) -> str | None:
    """Return the entity for the bridge's own firmware, which a bridge from the browser has."""
    if (entry := _entry(hass, mac, include_ignore=False)) is None or not mac:
        return None
    device = dr.async_get(hass).async_get_device(
        connections={(dr.CONNECTION_NETWORK_MAC, dr.format_mac(mac))}
    )
    # A bridge with its own YAML can have such an entity too, for a firmware from elsewhere
    if device is None or (device.manufacturer, device.model) != (MAKER, MODEL):
        return None
    for entity in er.async_entries_for_config_entry(er.async_get(hass), entry.entry_id):
        # ESPHome's dashboard adds one, too, for a bridge that it built. Its id is only the address.
        if entity.domain == UPDATE_DOMAIN and entity.unique_id != entry.unique_id:
            return entity.entity_id
    return None
