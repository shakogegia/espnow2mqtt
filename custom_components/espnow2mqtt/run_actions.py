"""Lets an automation run the actions of a device with their values.

A device can have actions that take several values, such as a text and for how long to show it.
Home Assistant has no entity for that. So the bridge says which actions each device has, and this
makes an action of Home Assistant for each of them, such as `espnow2mqtt.hall_display_show`, as
ESPHome does for a device on Wi-Fi.
"""

from collections.abc import Callable
import json
import logging
import math
import re
from typing import Any

from homeassistant.components import mqtt
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, ServiceCall, callback
from homeassistant.helpers import config_validation as cv, device_registry as dr
from homeassistant.helpers.service import async_set_service_schema
from homeassistant.util import slugify
from homeassistant.util.json import json_loads
import voluptuous as vol

from .const import DOMAIN
from .errors import error

_LOGGER = logging.getLogger(__name__)

TOPIC = re.compile(rf"{DOMAIN}/([0-9a-f]{{12}})/actions")
NAME = re.compile(r"[a-z0-9_]{1,32}")
VARIABLE = re.compile(r"[A-Za-z0-9_]+")
MAX_INT = 2**31 - 1
MAX_BYTES = 1980  # of all values together, kMaxContent of the library


def _whole_number(value: Any) -> int:
    """Return a number without a fraction. A template gives a text, so that passes too."""
    if isinstance(value, bool):
        raise vol.Invalid("expected a whole number")
    try:
        number = float(value)
    except (TypeError, ValueError) as err:
        raise vol.Invalid("expected a whole number") from err
    if not number.is_integer() or not -MAX_INT - 1 <= number <= MAX_INT:
        raise vol.Invalid("expected a whole number that fits 32 bits")
    return int(number)


def _number(value: Any) -> float:
    number: float = vol.Coerce(float)(value)
    if not math.isfinite(number):
        raise vol.Invalid("expected a number")
    return number


# The types of the bridge, with what checks a value and what the editor shows for it
TYPES: dict[str, tuple[Callable[[Any], Any], dict[str, Any]]] = {
    "bool": (cv.boolean, {"boolean": {}}),
    "int": (_whole_number, {"number": {"mode": "box", "step": 1}}),
    "float": (_number, {"number": {"mode": "box", "step": "any"}}),
    "string": (cv.string, {"text": {}}),
}

type Variables = dict[str, str]


def _actions(payload: str) -> dict[str, Variables]:
    """Return the actions that a bridge named, without what this version can't offer."""
    try:
        found = json_loads(payload) if payload else {}
    except ValueError:
        return {}
    if not isinstance(found, dict):
        return {}
    return {
        name: variables
        for name, variables in found.items()
        if NAME.fullmatch(name)
        and isinstance(variables, dict)
        and all(VARIABLE.fullmatch(key) and kind in TYPES for key, kind in variables.items())
    }


class RunActions:
    """The actions of all devices, each as an action of Home Assistant."""

    def __init__(self, hass: HomeAssistant, need_bridge: Callable[[str], object]) -> None:
        """Start with nothing. need_bridge raises if the bridge of a device can't take anything."""
        self._hass = hass
        self._need_bridge = need_bridge
        self._actions: dict[str, dict[str, Variables]] = {}  # by the address of the device
        self._registered: dict[str, tuple[str, str]] = {}  # the device and its action, by service

    async def async_subscribe(self) -> CALLBACK_TYPE:
        """Offer the actions of all devices until the returned function is called."""
        unsubscribe = [
            await mqtt.async_subscribe(self._hass, f"{DOMAIN}/+/actions", self._on_actions, qos=1),
            # The name of a device is in the name of its actions
            self._hass.bus.async_listen(dr.EVENT_DEVICE_REGISTRY_UPDATED, self._on_registry),
        ]

        @callback
        def stop() -> None:
            for one in unsubscribe:
                one()
            self._actions.clear()
            self._refresh()

        return stop

    @callback
    def _on_actions(self, msg: mqtt.ReceiveMessage) -> None:
        if not (found := TOPIC.fullmatch(msg.topic)):
            return
        if actions := _actions(str(msg.payload)):
            self._actions[found[1]] = actions
        else:
            self._actions.pop(found[1], None)
        self._refresh()

    @callback
    def _on_registry(self, event: Event[dr.EventDeviceRegistryUpdatedData]) -> None:
        if self._actions:
            self._refresh()

    def _device(self, mac: str) -> dr.DeviceEntry | None:
        # The devices of a bridge belong to Home Assistant's MQTT integration
        if not (entries := self._hass.config_entries.async_entries(mqtt.DOMAIN)):
            return None
        return dr.async_get(self._hass).async_get_device_by_identifier(
            (mqtt.DOMAIN, f"{DOMAIN}_{mac}"), entries[0].entry_id
        )

    @callback
    def _refresh(self) -> None:
        """Make the actions of Home Assistant match what the devices have."""
        wanted: dict[str, tuple[str, str]] = {}
        names: dict[str, str] = {}
        # Home Assistant hears of a device and of its actions in any order
        found = [(entry, mac) for mac in self._actions if (entry := self._device(mac))]
        # The oldest first, so that a new device never takes over the action of another one
        for entry, mac in sorted(found, key=lambda one: (one[0].created_at, one[1])):
            if not (device := entry.name_by_user or entry.name):
                continue
            for action in self._actions[mac]:
                service = slugify(f"{device}_{action}")
                if service in wanted:
                    service = f"{service}_{mac[-6:]}"  # two devices with the same name
                wanted[service] = (mac, action)
                names[service] = device
        services = self._hass.services
        for service in set(self._registered) - set(wanted):
            services.async_remove(DOMAIN, service)
        for service, (mac, action) in wanted.items():
            variables = self._actions[mac][action]
            schema = vol.Schema(
                {vol.Required(name): TYPES[kind][0] for name, kind in variables.items()}
            )
            services.async_register(DOMAIN, service, self._run, schema)
            async_set_service_schema(
                self._hass,
                DOMAIN,
                service,
                {
                    "name": f"{names[service]}: {action}",
                    "description": f"Runs the action '{action}' on the device, through its bridge.",
                    "fields": {
                        name: {"name": name, "required": True, "selector": TYPES[kind][1]}
                        for name, kind in variables.items()
                    },
                },
            )
        self._registered = wanted

    async def _run(self, call: ServiceCall) -> None:
        mac, action = self._registered[call.service]
        # The bridge wants each value with its type, and nothing else
        values = {name: call.data[name] for name in self._actions[mac][action]}
        # As short as it can be, because the bridge passes it on as it is
        text = json.dumps(values, ensure_ascii=False, separators=(",", ":"))
        if (size := len(text.encode())) > MAX_BYTES:
            raise error("values_too_long", size=str(size), most=str(MAX_BYTES))
        self._need_bridge(mac)
        await mqtt.async_publish(self._hass, f"{DOMAIN}/{mac}/set/{action}", text, qos=1)
