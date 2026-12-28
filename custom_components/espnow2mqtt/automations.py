"""Automations that do the same as direct control, or could be direct control.

It is fine to miss one, such as one with a template. But one that a bridge would run differently
must never be offered for a move.
"""

from collections.abc import Callable, Iterable, Mapping
from dataclasses import dataclass
from typing import Any, Final

from homeassistant.components.automation import DATA_COMPONENT
from homeassistant.components.binary_sensor.device_trigger import TURNED_OFF, TURNED_ON
from homeassistant.core import CALLBACK_TYPE, Event, EventStateChangedData, HomeAssistant, callback
from homeassistant.helpers import entity_registry as er
from homeassistant.helpers.storage import Store
from homeassistant.helpers.target import TargetSelection, async_extract_referenced_entity_ids
from homeassistant.helpers.template import is_template_string

from .const import DOMAIN
from .links import (
    Link,
    can_do,
    can_start,
    commands_for,
    event_types,
    needs_version,
    trigger_kind,
)

type Components = Mapping[tuple[str, str], dict[str, Any]]  # by MAC address and key

# The actions of Home Assistant that direct control has too
SWITCHED: Final = ("light", "switch", "fan", "siren", "humidifier")
SWITCHES: Final = {"toggle": "TOGGLE", "turn_on": "ON", "turn_off": "OFF"}
COVERS: Final = {"open_cover": "OPEN", "close_cover": "CLOSE", "stop_cover": "STOP"}
POSITION: Final = "set_cover_position"

# The triggers for one kind of binary sensor, such as motion.detected
SENSORS: Final = ("motion", "occupancy", "vibration", "moisture", "door", "window", "garage_door")
SENSOR_STATES: Final = {"detected": "on", "cleared": "off", "opened": "on", "closed": "off"}

TARGETS: Final = ("entity_id", "device_id", "area_id", "floor_id", "label_id")
# What a trigger and an action can have without a change of what they do
LABELS: Final = ("id", "alias", "enabled", "metadata", "note")
CHANGES: Final = ("to", "from", "not_to", "not_from")
NO_STATE: Final = {"unavailable", "unknown"}


@dataclass(frozen=True)
class Start:
    """What starts an automation."""

    entities: frozenset[str]
    when: tuple[str, ...]  # As in a link. Nothing is for all that happens to the entity
    exact: bool = True  # A link starts at the same moments


@dataclass(frozen=True)
class Act:
    """What an automation does to entities."""

    entities: frozenset[str]
    command: str  # As in a link
    exact: bool = True  # A link does nothing else and nothing less


@dataclass(frozen=True)
class Automation:
    """What could be read of an automation."""

    entity_id: str
    key: str  # Stays the same if the user renames it
    name: str
    starts: tuple[Start, ...]
    acts: tuple[Act, ...]
    has_conditions: bool
    is_simple: bool  # It has nothing that was not read


def _list(value: Any) -> list[Any]:
    if value is None:
        return []
    return value if isinstance(value, list) else [value]


def _first(config: Mapping[str, Any], *names: str) -> Any:
    """Return what a part has under its new or its old name."""
    return next((config[name] for name in names if name in config), None)


def _has_only(config: Mapping[str, Any], *names: str) -> bool:
    return not config.keys() - {*LABELS, *names}


def _number(value: Any) -> str | None:
    """Return a limit as a link has it. Nothing for an entity that has the limit."""
    try:
        number = float(value)
    except TypeError, ValueError:
        return None
    return str(int(number)) if number.is_integer() else str(number)


def _entities(hass: HomeAssistant, config: Mapping[str, Any]) -> frozenset[str]:
    """Return the entities of a target. A group stays one entity, because it can change."""
    target = {
        name: [part.strip() for v in _list(config[name]) for part in str(v).split(",")]
        for name in TARGETS
        if config.get(name)
    }
    # An entity that was chosen in a device trigger or a device action has its ID in the registry
    entities = er.async_get(hass)
    target["entity_id"] = [
        er.async_resolve_entity_id(entities, entity) or entity
        for entity in target.get("entity_id", [])
    ]
    found = async_extract_referenced_entity_ids(hass, TargetSelection(target), expand_group=False)
    return frozenset(found.referenced | found.indirectly_referenced)


def _crossed(config: Mapping[str, Any]) -> tuple[str, bool] | None:
    """Return the limit of a trigger for a number, and if a link can have it."""
    sides = [side for side in ("above", "below") if config.get(side) is not None]
    if len(sides) != 1:
        return None
    limit = _number(config[sides[0]])
    # It starts again as soon as the value was on the other side of the limit
    return f"{sides[0]} {limit or 0} {limit or 0}", limit is not None


def read_start(hass: HomeAssistant, config: Mapping[str, Any]) -> Start | None:
    """Return what a trigger waits for, if direct control knows something like it."""
    kind = _first(config, "trigger", "platform")
    options = config.get("options") or {}
    if config.get("for") or (isinstance(options, Mapping) and options.get("for")):
        return None
    match kind:
        case "state":
            entities = _entities(hass, config)
            to = _list(config.get("to"))
            if config.get("attribute") == "event_type":
                # Not for the second of two equal presses, because the attribute stays the same
                return Start(entities, tuple(map(str, to)), exact=False) if to else None
            before = {"on": ["off"], "off": ["on"]}.get(str(to[0]) if to else "")
            plain = (
                _has_only(config, "trigger", "platform", "entity_id", *CHANGES)
                and _list(config.get("from")) in ([], before)
                # A link doesn't start then either
                and {*_list(config.get("not_from")), *_list(config.get("not_to"))} <= NO_STATE
            )
            return Start(entities, tuple(map(str, to)), exact=plain)
        case "numeric_state" if limit := _crossed(config):
            plain = _has_only(config, "trigger", "platform", "entity_id", "above", "below")
            return Start(_entities(hass, config), (limit[0],), exact=plain and limit[1])
        case "event.received":
            types = tuple(map(str, _list(options.get("event_type"))))
            return Start(_entities(hass, config.get("target") or {}), types) if types else None
        case "device" if config.get("domain") == "binary_sensor":
            entities = _entities(hass, {"entity_id": config.get("entity_id")})
            if config.get("type") in TURNED_ON:
                return Start(entities, ("on",))
            if config.get("type") in TURNED_OFF:
                return Start(entities, ("off",))
        case "device" if config.get("domain") == "sensor" and (limit := _crossed(config)):
            entities = _entities(hass, {"entity_id": config.get("entity_id")})
            return Start(entities, (limit[0],), exact=limit[1])
        case str() if "." in kind:
            sensor, _, happens = kind.partition(".")
            if sensor in SENSORS and happens in SENSOR_STATES:
                entities = _entities(hass, config.get("target") or {})
                return Start(entities, (SENSOR_STATES[happens],))
    return None


def _brightness(data: Mapping[str, Any]) -> str | None:
    """Return the brightness of an action for a light as a link has it."""
    match dict(data):
        case {"brightness": int() as brightness, **more} if not more:
            return f"brightness={brightness}"
        case {"brightness_pct": int() | float() as percent, **more} if not more:
            return f"brightness={round(255 * percent / 100)}"
    return None


def read_act(hass: HomeAssistant, config: Mapping[str, Any]) -> Act | None:
    """Return what an action does, if direct control can do something like it."""
    if "device_id" in config and "domain" in config:
        # Chosen under the device. It has no more than what it does and its entity
        name = f"{config['domain']}.{config.get('type')}"
        target: Mapping[str, Any] = {"entity_id": config.get("entity_id")}
        data = {k: v for k, v in config.items() if k in ("brightness_pct", "flash", "position")}
        plain = _has_only(config, "device_id", "domain", "type", "entity_id", *data)
        if name == "cover.set_position":
            name = f"cover.{POSITION}"
        elif config["domain"] == "cover":
            name += "_cover"
    else:
        name = _first(config, "action", "service")
        data = dict(config.get("data") or {}) if isinstance(config.get("data"), Mapping) else {}
        target = config.get("target") or {}
        if not isinstance(name, str) or not isinstance(target, Mapping):
            return None
        # Where older automations have it
        target = {
            **{k: v for place in (config, data) for k, v in place.items() if k in TARGETS},
            **target,
        }
        data = {k: v for k, v in data.items() if k not in TARGETS}
        plain = (
            _has_only(config, "action", "service", "data", "target", "entity_id")
            and isinstance(config.get("data") or {}, Mapping)  # or a template
            and not is_template_string(str(target))
        )
    domain, _, service = name.partition(".")
    # More lights can come into an area or get a label later
    plain = plain and target.keys() <= {"entity_id", "device_id"}
    entities = _entities(hass, target)
    if domain != "homeassistant":
        # A name of something else can stand for more, such as a group or "all"
        named = _entities(hass, {"entity_id": target.get("entity_id")})
        plain = plain and all(e.startswith(f"{domain}.") for e in named)
        entities = frozenset(e for e in entities if e.startswith(f"{domain}."))
    if domain in SWITCHED or domain == "homeassistant":
        if (command := SWITCHES.get(service)) is None:
            return None
        if data and command == "ON" and domain == "light" and (value := _brightness(data)):
            return Act(entities, f"{command},{value}", plain)
        return Act(entities, command, plain and not data)
    if domain == "cover" and service == POSITION and isinstance(data.get("position"), int):
        return Act(entities, f"position={data['position']}", plain and len(data) == 1)
    if domain == "cover" and service in COVERS:
        return Act(entities, COVERS[service], plain and not data)
    return None


def _read_all[Part](
    hass: HomeAssistant,
    read: Callable[[HomeAssistant, Mapping[str, Any]], Part | None],
    value: Any,
) -> tuple[tuple[Part, ...], bool]:
    """Return what could be read of a list, and if that is all of it."""
    found = [
        # A template can turn a part off, and only Home Assistant knows when
        read(hass, part)
        if isinstance(part, Mapping) and part.get("enabled", True) is True
        else None
        for part in _turned_on(value)
    ]
    return tuple(part for part in found if part is not None), None not in found


def _turned_on(value: Any) -> list[Any]:
    """Return the triggers, conditions or actions that the user has not turned off."""
    return [
        part
        for part in _list(value)
        if not isinstance(part, Mapping) or part.get("enabled", True) is not False
    ]


def read_automation(
    hass: HomeAssistant, entity_id: str, key: str, name: str, config: Mapping[str, Any]
) -> Automation | None:
    """Read an automation, if it has something in common with direct control."""
    starts, all_starts = _read_all(hass, read_start, _first(config, "triggers", "trigger"))
    acts, all_acts = _read_all(hass, read_act, _first(config, "actions", "action"))
    if not starts or not acts:
        return None
    conditions = _turned_on(_first(config, "conditions", "condition"))
    return Automation(
        entity_id,
        key,
        name,
        starts,
        acts,
        has_conditions=bool(conditions),
        is_simple=all_starts and all_acts and not conditions,
    )


def _starts(automation: Automation, start: Start, component: dict[str, Any]) -> list[str]:
    """Return what of an entity starts an automation, as links have it."""
    kind = trigger_kind(component)
    if kind is None:
        return []
    if start.when:
        return [when for when in start.when if can_start(component, when)]
    # Without a filter in the trigger, a condition can have it
    if kind == "value" or (automation.has_conditions and len(event_types(component)) != 1):
        return []
    return event_types(component) if kind == "event" else ["on", "off"]


def links_of(
    automation: Automation, entities: Mapping[str, tuple[str, str]], components: Components
) -> list[dict[str, str]]:
    """Return what an automation has in common with direct control, as links without their key."""
    links = []
    for start in automation.starts:
        for source in sorted(start.entities & entities.keys()):
            for when in _starts(automation, start, components[entities[source]]):
                for act in automation.acts:
                    for target in sorted(act.entities & entities.keys()):
                        if not commands_for(components[entities[target]]):
                            continue
                        link = {
                            **dict(zip(("source", "trigger"), entities[source], strict=True)),
                            "when": when,
                            **dict(zip(("target", "control"), entities[target], strict=True)),
                            "command": act.command,
                        }
                        if link not in links:
                            links.append(link)
    return links


def can_move(
    hass: HomeAssistant,
    automation: Automation,
    entities: Mapping[str, tuple[str, str]],
    components: Components,
    links_version: int,
) -> bool:
    """Return if direct control does exactly the same as an automation."""
    if not automation.is_simple or len(automation.starts) != 1:
        return False
    (start,) = automation.starts
    targets = [target for act in automation.acts for target in act.entities]
    if (
        not start.exact
        or not all(act.exact for act in automation.acts)
        # They share a row, which does one thing
        or len({act.command for act in automation.acts}) != 1
        or len(start.entities) != 1
        or not targets
        or not {*start.entities, *targets} <= entities.keys()
    ):
        return False
    (starter,) = start.entities
    source = components[entities[starter]]
    if len(_starts(automation, start, source)) != 1:
        return False
    is_event = trigger_kind(source) == "event"
    if trigger_kind(source) == "value":
        # The user can choose another unit, and the bridge knows only that of the device
        state = hass.states.get(starter)
        unit = state and state.attributes.get("unit_of_measurement")
        if not state or unit != source.get("unit_of_measurement"):
            return False
    links = links_of(automation, entities, components)
    return bool(links) and all(
        link["source"] != link["target"]
        and (is_event or link["command"] != "TOGGLE")
        and can_do(components[link["target"], link["control"]], link["command"])
        and needs_version(Link(key_mark="", **link), source) <= links_version
        for link in links
    )


class Automations:
    """Knows what the automations of Home Assistant have in common with direct control."""

    def __init__(self, hass: HomeAssistant, changed: CALLBACK_TYPE) -> None:
        """Start without having read any."""
        self._hass = hass
        self._changed = changed
        self._read: list[Automation] | None = None
        # What the user doesn't want to hear about, by the key of the automation
        self._hidden: dict[str, list[str]] = {}
        self._store: Store[dict[str, list[str]]] = Store(hass, 1, f"{DOMAIN}.automations")
        self._unsubscribe: CALLBACK_TYPE | None = None

    async def async_start(self) -> None:
        """Load what is hidden, and follow the changes of the automations."""
        self._hidden = await self._store.async_load() or {}
        self._unsubscribe = self._hass.bus.async_listen(
            "state_changed", self._on_state, _is_changed_automation
        )

    @callback
    def async_stop(self) -> None:
        """Stop following."""
        if self._unsubscribe:
            self._unsubscribe()

    @callback
    def async_forget(self) -> None:
        """Read them again next time, because a target can have other entities now."""
        self._read = None

    @callback
    def _on_state(self, event: Event[EventStateChangedData]) -> None:
        self.async_forget()
        self._changed()

    def _all(self) -> list[Automation]:
        if self._read is None:
            component = self._hass.data.get(DATA_COMPONENT)
            found = [
                read_automation(
                    self._hass,
                    entity.entity_id,
                    entity.unique_id or entity.entity_id,
                    state.name,
                    entity.raw_config,
                )
                for entity in (component.entities if component else ())
                if entity.is_on
                and entity.raw_config
                and (state := self._hass.states.get(entity.entity_id))
            ]
            self._read = [read for read in found if read]
        return self._read

    def snapshot(
        self, entities: Mapping[str, tuple[str, str]], components: Components, links_version: int
    ) -> list[dict[str, Any]]:
        """Return the automations that are about these entities of the devices of one bridge."""
        return [
            {
                "entity_id": read.entity_id,
                "name": read.name,
                "links": links,
                "can_move": can_move(self._hass, read, entities, components, links_version),
                "hidden": self._hidden.get(read.key, []),
            }
            for read in self._all()
            if (links := links_of(read, entities, components))
        ]

    async def async_hide(self, entity_id: str, about: str, *, hidden: bool) -> None:
        """Say no more about an automation, or do so again."""
        read = next((a for a in self._all() if a.entity_id == entity_id), None)
        if read is None:
            return
        others = [other for other in self._hidden.get(read.key, []) if other != about]
        self._hidden[read.key] = [*others, about] if hidden else others
        self._changed()
        await self._store.async_save(self._still_there())

    def _still_there(self) -> dict[str, list[str]]:
        component = self._hass.data.get(DATA_COMPONENT)
        keys: Iterable[str] = (
            entity.unique_id or entity.entity_id
            for entity in (component.entities if component else ())
        )
        return {key: about for key in keys if (about := self._hidden.get(key))}


@callback
def _is_changed_automation(data: EventStateChangedData) -> bool:
    """Return if an automation is new, gone, or turned on or off. A run changes only attributes."""
    old, new = data["old_state"], data["new_state"]
    return data["entity_id"].startswith("automation.") and (
        old is None or new is None or old.state != new.state or old.name != new.name
    )
