"""What each device may do in Home Assistant, and what it asked for.

A device can ask to run an action and to read states. Nothing happens until a person allows it.
An answer is for the device that has a certain key. Whoever pairs under its address later has to
ask again.
A request is a tuple: ("action", action, entity or "") or ("state", entity, attribute or "").
"""

from collections.abc import Iterable
import json
import logging
import re
from typing import Any, Final

from homeassistant.components import automation, mqtt, persistent_notification
from homeassistant.core import (
    CALLBACK_TYPE,
    Context,
    Event,
    EventStateChangedData,
    HomeAssistant,
    State,
    callback,
)
from homeassistant.exceptions import TemplateError
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers.event import async_track_state_change_event
from homeassistant.helpers.json import JSONEncoder
from homeassistant.helpers.start import async_at_started
from homeassistant.helpers.storage import Store
from homeassistant.helpers.template import Template
from homeassistant.util.json import json_loads

from .const import DOMAIN
from .markdown import as_text

_LOGGER = logging.getLogger(__name__)

type Request = tuple[str, str, str]

ACTION: Final = "action"
STATE: Final = "state"

NAME = re.compile(r"[a-z0-9_]+\.[a-z0-9_]+")
PATH = re.compile(rf"({NAME.pattern})(?:#([a-z0-9_]+))?")

# The bridge that has the device, its epoch, and a mark of the device's key
OWNER = re.compile(r"[0-9a-f]{12} [0-9]+ ([0-9a-f]{16})")

# A target inside the data would get around the approval of the entity
TARGETS = {"entity_id", "device_id", "area_id", "floor_id", "label_id", "target"}

# Without an entity, no approval says what the action may reach. So names of targets are refused
# at any depth, as in the blueprint.
TARGET_NAME = re.compile(
    r"(.*_)?((entity|device|area|floor|label)_ids?|entities|targets?)", re.DOTALL
)

BLUEPRINT = "device_actions.yaml"
STATESTREAM = "mqtt_statestream"
BASE_TOPIC = "statestream/"

# With this in place of an action, a device fires the event that it names in place of an entity.
# It is the name that ESPHome has for it, and no action of Home Assistant has that name.
EVENT = "homeassistant.event"
# A device on Wi-Fi can fire only events of ESPHome, and so can one here
EVENT_NAME = re.compile(r"esphome\.[a-z0-9_]+")
# In the data of a call: the values that are templates, then the variables for them, as
# `data_template` and `variables` of ESPHome on Wi-Fi. No action has a field with that name,
# because it is Home Assistant's old word for the data itself
TEMPLATES = "data_template"

MAX_WAITING_ACTIONS = 8  # per device, so that a broken one can't fill the page
BRIDGE_TIME = "bridge.time"  # a bridge that is too old to tell it asks for it here
MAX_WATCHED = 32  # per device, as on the bridge

# What tells the bridge which states a device may read
MAY_READ = f"{DOMAIN}/{{}}/may_read"


def stored_decisions(hass: HomeAssistant) -> Store[dict[str, list[list[Any]]]]:
    """Return the file that keeps the decisions."""
    return Store(hass, 1, f"{DOMAIN}.approvals")


def stored_keys(hass: HomeAssistant) -> Store[dict[str, str]]:
    """Return the file that says which key each device had when a person decided."""
    return Store(hass, 1, f"{DOMAIN}.keys")


def valid_request(value: Any) -> Request:
    """Return a request that came over the page's connection. Raises ValueError."""
    if isinstance(value, list) and len(value) == 3 and all(isinstance(v, str) for v in value):
        kind, name, rest = value
        rest_ok = not rest or re.fullmatch(NAME if kind == ACTION else r"[a-z0-9_]+", rest)
        if kind in (ACTION, STATE) and NAME.fullmatch(name) and rest_ok:
            return kind, name, rest
    raise ValueError("not a request")


def _are_templates(value: Any) -> bool:
    """Return if this is what a device sends for the templates of a call."""
    return (
        isinstance(value, list)
        and len(value) == 2
        and all(isinstance(part, dict) for part in value)
        and all(isinstance(text, str) for text in value[0].values())
        # What the call is for is a part of what the person allowed
        and not TARGETS & value[0].keys()
    )


def _names_target(value: Any) -> bool:
    """Return if a key anywhere in the data of a call names what the action is for."""
    if isinstance(value, dict):
        return any(TARGET_NAME.fullmatch(k) or _names_target(v) for k, v in value.items())
    return isinstance(value, list) and any(_names_target(v) for v in value)


class Approvals:
    """Asks a person once, remembers the answer and acts on it."""

    def __init__(self, hass: HomeAssistant) -> None:
        """Start without decisions."""
        self._hass = hass
        self._store = stored_decisions(hass)
        self._decisions: dict[str, dict[Request, bool]] = {}
        self._key_store = stored_keys(hass)
        self._keys: dict[str, str] = {}
        self._waiting: dict[str, list[Request]] = {}  # actions only
        self._watched: dict[str, list[Request]] = {}
        # What the notification is about, None if it may be from before a reload
        self._notified: set[tuple[str, Request]] | None = None
        self._published: dict[str, str] = {}  # what the broker has, by topic
        self._stop_tracking: CALLBACK_TYPE | None = None
        self._stop_waiting_for_start: CALLBACK_TYPE | None = None
        self._started = False

    async def async_start(self) -> None:
        """Load the decisions, and share states once Home Assistant has them."""
        for mac, decisions in (await self._store.async_load() or {}).items():
            self._decisions[mac] = {(k, n, r): allowed for k, n, r, allowed in decisions}
        self._keys = await self._key_store.async_load() or {}
        self._stop_waiting_for_start = async_at_started(self._hass, self._on_started)

    @callback
    def async_stop(self) -> None:
        """Stop sharing states. The broker keeps the last ones."""
        for stop in (self._stop_waiting_for_start, self._stop_tracking):
            if stop:
                stop()
        self._stop_waiting_for_start = self._stop_tracking = None
        self._started = False

    # What the page shows

    def requests(self, mac: str) -> list[Request]:
        """Return what waits for an answer."""
        decided = self._decisions.get(mac, {})
        asked = [*self._waiting.get(mac, []), *self._watched.get(mac, [])]
        return [request for request in asked if request not in decided]

    def decisions(self, mac: str) -> list[tuple[Request, bool]]:
        """Return the answers, and if each one was yes."""
        return sorted(self._decisions.get(mac, {}).items())

    def key_mark(self, mac: str) -> str | None:
        """Return the mark of the key that a device has now, if a bridge has said it."""
        return self._keys.get(mac)

    # What a person decides

    async def async_decide(self, mac: str, request: Request, allowed: bool | None) -> None:
        """Remember an answer. None forgets it, and the device can ask again."""
        decisions = self._decisions.setdefault(mac, {})
        if allowed is None:
            decisions.pop(request, None)
        else:
            decisions[request] = allowed
        if waiting := self._waiting.get(mac):
            self._waiting[mac] = [r for r in waiting if r != request]
        await self._async_decided()

    async def async_forget(self, mac: str) -> None:
        """Drop everything about a device that is gone."""
        self._watched.pop(mac, None)
        if self._keys.pop(mac, None):
            self._publish(MAY_READ.format(mac), "")
            self._published.pop(MAY_READ.format(mac), None)
            await self._key_store.async_save(self._keys)
        await self._async_drop_answers(mac)

    @callback
    def async_owner(self, mac: str, payload: str) -> None:
        """Take what the bridge says about the key of a device. A new one ends the answers."""
        found = OWNER.fullmatch(payload)
        if not found or self._keys.get(mac) == found[1]:
            return
        # An answer from before this was kept is for the key that the device has now
        known = mac in self._keys
        self._keys[mac] = found[1]
        self._hass.async_create_task(self._key_store.async_save(self._keys))
        if known:
            self._hass.async_create_task(self._async_drop_answers(mac))
        else:
            self._say_who_reads()

    async def _async_drop_answers(self, mac: str) -> None:
        self._waiting.pop(mac, None)
        had_answers = self._decisions.pop(mac, None)
        self._say_who_reads()
        if had_answers:
            await self._async_decided()

    async def _async_decided(self) -> None:
        await self._store.async_save(
            {
                mac: [[*request, allowed] for request, allowed in decisions.items()]
                for mac, decisions in self._decisions.items()
                if decisions
            }
        )
        self._share()

    @callback
    def async_notify(self, names: dict[str, str]) -> None:
        """Show one notification for as long as something waits.

        One that a person dismissed comes back only when the requests change.
        """
        waiting = {(mac, request) for mac in names for request in self.requests(mac)}
        if waiting == self._notified:
            return
        self._notified = waiting
        asking = [as_text(name) for mac, name in names.items() if self.requests(mac)]
        ident = f"{DOMAIN}_requests"
        if not asking:
            persistent_notification.async_dismiss(self._hass, ident)
            return
        persistent_notification.async_create(
            self._hass,
            f"{', '.join(asking)} asked to use something in Home Assistant. "
            f"[Allow or refuse it](/{DOMAIN})",
            "ESP-NOW device asks for permission",
            ident,
        )

    # Actions

    async def async_call(self, mac: str, call: dict[str, Any]) -> str:
        """Run an action if it is allowed. Returns what happened."""
        action, entity_id = call.get("action"), call.get("entity_id") or ""
        try:
            request = valid_request([ACTION, action, entity_id])
            data = json_loads(call.get("data") or "{}")
        except TypeError, ValueError:
            return "invalid"
        if not isinstance(data, dict):
            return "invalid"
        templates = data.pop(TEMPLATES, None)
        if templates is not None and not _are_templates(templates):
            return "invalid"
        if fires := action == EVENT:
            if not EVENT_NAME.fullmatch(entity_id):
                return "invalid"
        else:
            if TARGETS & data.keys() or (not entity_id and _names_target(data)):
                return "invalid"
            if self._has_blueprint(mac):
                return "blueprint"
            domain, name = action.split(".")
            if not self._hass.services.has_service(domain, name):
                return "missing"

        allowed = self._decisions.get(mac, {}).get(request)
        if allowed is None:
            waiting = self._waiting.setdefault(mac, [])
            if request not in waiting and len(waiting) < MAX_WAITING_ACTIONS:
                waiting.append(request)
            return "asked"
        if not allowed:
            return "refused"
        if templates:
            try:
                data |= self._rendered(*templates)
            except TemplateError as err:
                _LOGGER.warning("%s asked for %s with a template that failed: %s", mac, action, err)
                return "failed"
        if fires:
            # As ESPHome's integration does it, so that an automation can ask which device it was
            self._hass.bus.async_fire(
                entity_id, {**data, "device_id": self._device_id(mac)}, context=Context()
            )
            return "ran"
        if entity_id:
            data["entity_id"] = entity_id
        try:
            await self._hass.services.async_call(
                domain, name, data, blocking=True, context=Context()
            )
        except Exception as err:  # noqa: BLE001 - an action can fail in any way
            _LOGGER.warning("%s asked for %s, which failed: %s", mac, action, err)
            return "failed"
        return "ran"

    def _rendered(self, templates: dict[str, str], variables: dict[str, Any]) -> dict[str, Any]:
        """Fill in the templates of a call, as ESPHome's integration does it.

        They see the variables of the device and no states: a device reads only what a person
        allowed, and a template could hand any state to an action that the device can watch.
        """
        return {
            key: Template(text, self._hass).async_render(variables, limited=True)
            for key, text in templates.items()
        }

    def _device_id(self, mac: str) -> str | None:
        """Return the id that Home Assistant has for a device, which belongs to its MQTT integration."""
        if not (entries := self._hass.config_entries.async_entries(mqtt.DOMAIN)):
            return None
        device = dr.async_get(self._hass).async_get_device_by_identifier(
            (mqtt.DOMAIN, f"{DOMAIN}_{mac}"), entries[0].entry_id
        )
        return device.id if device else None

    def _has_blueprint(self, mac: str) -> bool:
        """Return if an automation already runs the device's actions."""
        component = self._hass.data.get(automation.DATA_COMPONENT)
        for entity in component.entities if component else ():
            blueprint = (entity.raw_config or {}).get("use_blueprint") or {}
            if (
                entity.is_on
                and str(blueprint.get("path", "")).endswith(BLUEPRINT)
                and (blueprint.get("input") or {}).get("device_mac") == mac
            ):
                return True
        return False

    # States

    @callback
    def async_watch(self, mac: str, payload: str) -> None:
        """Take the list of states that a device wants."""
        try:
            paths = json_loads(payload or "[]")
        except ValueError:
            return
        wanted = []
        for path in paths[:MAX_WATCHED] if isinstance(paths, list) else ():
            found = PATH.fullmatch(path) if isinstance(path, str) else None
            if found and path != BRIDGE_TIME:
                wanted.append((STATE, found[1], found[2] or ""))
        self._watched[mac] = wanted
        self._say_who_reads()

    @callback
    def async_share_again(self) -> None:
        """Publish all shared states, because the broker may have lost them."""
        self._published.clear()
        self._share()

    @callback
    def _on_started(self, hass: HomeAssistant) -> None:
        self._started = True
        self._share()

    def _shared(self) -> Iterable[Request]:
        return {
            request
            for decisions in self._decisions.values()
            for request, allowed in decisions.items()
            if allowed and request[0] == STATE
        }

    def _say_who_reads(self) -> None:
        """Tell the bridges which states each device may read. One without a list gets all."""
        if not self._started:
            return
        for mac, mark in self._keys.items():
            text = ""
            # What that shares is for every device, also for those without an answer here
            if STATESTREAM not in self._hass.config.components:
                watched = self._watched.get(mac, [])
                allowed = [
                    request
                    for request, yes in self._decisions.get(mac, {}).items()
                    if yes and request[0] == STATE
                ]
                allowed.sort(key=lambda request: (request not in watched, request))
                text = " ".join([mark, *map(_path, allowed[:MAX_WATCHED])])
            self._publish(MAY_READ.format(mac), text)

    def _share(self) -> None:
        """Publish what is allowed now, and clear what no longer is."""
        if not self._started:
            return
        if self._stop_tracking:
            self._stop_tracking()
            self._stop_tracking = None
        # First, so that the bridge passes on nothing that a device may no longer read
        self._say_who_reads()
        shared = self._shared()
        before = {topic for topic in self._published if topic.startswith(BASE_TOPIC)}
        for topic in before - {_topic(request) for request in shared}:
            # mqtt_statestream may publish the same state for a device without an approval
            if STATESTREAM not in self._hass.config.components:
                self._publish(topic, "")
            self._published.pop(topic, None)
        entities = {entity_id for _, entity_id, _ in shared}
        if entities:
            self._stop_tracking = async_track_state_change_event(
                self._hass, entities, self._on_state
            )
        for entity_id in entities:
            self._publish_entity(entity_id, self._hass.states.get(entity_id))

    @callback
    def _on_state(self, event: Event[EventStateChangedData]) -> None:
        self._publish_entity(event.data["entity_id"], event.data["new_state"])

    def _publish_entity(self, entity_id: str, state: State | None) -> None:
        for request in self._shared():
            _, shared, attribute = request
            if shared != entity_id:
                continue
            # An empty message removes the value, and the device sees it as unknown
            text = ""
            if state and not attribute:
                text = state.state
            elif state and attribute in state.attributes:
                text = json.dumps(state.attributes[attribute], cls=JSONEncoder)
            self._publish(_topic(request), text)

    def _publish(self, topic: str, text: str) -> None:
        # All of them go out again after a reconnect
        if self._published.get(topic) == text or not mqtt.is_connected(self._hass):
            return
        self._published[topic] = text
        self._hass.async_create_task(mqtt.async_publish(self._hass, topic, text, 1, retain=True))


async def async_forget_who_reads(hass: HomeAssistant) -> None:
    """Take the lists back. Without this integration, nobody would change them any more."""
    if not hass.config_entries.async_loaded_entries(mqtt.DOMAIN) or not mqtt.is_connected(hass):
        return
    for mac in await stored_keys(hass).async_load() or {}:
        await mqtt.async_publish(hass, MAY_READ.format(mac), "", 1, retain=True)


def _path(request: Request) -> str:
    """Return how a device names a state."""
    _, entity_id, attribute = request
    return f"{entity_id}#{attribute}" if attribute else entity_id


def _topic(request: Request) -> str:
    """Return the topic of a state, as mqtt_statestream names it."""
    _, entity_id, attribute = request
    return f"{BASE_TOPIC}{entity_id.replace('.', '/')}/{attribute or 'state'}"
