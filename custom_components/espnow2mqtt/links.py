"""What a bridge does by itself after an event or a measurement, without Home Assistant.

The list is a retained message on a topic of the bridge, one line per link. The bridge checks it
again, and lib/espnow2mqtt/src/espnow2mqtt/links.h has the same rules.
"""

from collections.abc import Iterable
from dataclasses import dataclass, replace
import re
from typing import Any, Final

FORMAT: Final = "e2m-links-1"
LINE = re.compile(
    r"(?P<source>[0-9a-f]{12}) (?P<key_mark>[0-9a-f]{16}) (?P<trigger>\S+)"
    r" (?P<target>[0-9a-f]{12}) (?P<control>\S+) (?P<command>\S+) (?P<when>.+)"
)
NUMBER = r"-?[0-9]+(?:\.[0-9]+)?"
LIMITS = re.compile(rf"(?P<side>above|below) (?P<begin>{NUMBER}) (?P<end>{NUMBER})")
# With the seconds until the bridge undoes it
ACTION = re.compile(r"(?P<command>.+?)(?:\+(?P<seconds>[0-9]{1,5}))?")
MAX_SECONDS = 24 * 60 * 60

DOORS = ("door", "garage", "gate")
CAN_END = ("ON", "OFF", "OPEN", "CLOSE")
CAN_DIM = ("BRIGHTER", "DARKER")
BRIGHTNESS = re.compile(r"ON,brightness=([0-9]{1,3})")


@dataclass(frozen=True)
class Link:
    """An entity of one device that sets a control of another one."""

    source: str
    key_mark: str  # of the source, so that it is not for whatever pairs under its address later
    trigger: str
    when: str  # an event type, "on", "off", "above 60 57" or "below 18 19"
    target: str
    control: str
    command: str  # "ON+300" is off again 300 seconds after the end of what started it

    def same_place(self, other: "Link") -> bool:
        """Return if both are for the same trigger and control, whatever they do to it."""
        return replace(self, key_mark="", command="") == replace(other, key_mark="", command="")


def parse_links(text: str) -> list[Link]:
    """Return the links in a message. Leaves out what it can't read."""
    head, *lines = text.split("\n")
    if head != FORMAT:
        return []
    return [Link(**found.groupdict()) for line in lines if (found := LINE.fullmatch(line))]


def links_text(links: Iterable[Link]) -> str:
    """Return the message with these links. An empty list is a message too."""
    lines = [
        f"{k.source} {k.key_mark} {k.trigger} {k.target} {k.control} {k.command} {k.when}"
        for k in links
    ]
    return "\n".join([FORMAT, *lines])


def commands_for(component: dict[str, Any]) -> list[str]:
    """Return what a link can do to an entity. Nothing for a lock, a door or a setting."""
    if component.get("entity_category") == "config":
        return []
    match component.get("platform"):
        case "light" if "brightness_template" in component:
            return ["TOGGLE", "ON", "OFF", *CAN_DIM]
        case "light" | "switch" | "fan" | "siren" | "humidifier":
            return ["TOGGLE", "ON", "OFF"]
        case "cover" if component.get("device_class") not in DOORS:
            # Null says that it can't stop
            can_stop = component.get("payload_stop", "STOP") is not None
            return ["OPEN", "CLOSE", *(["STOP"] if can_stop else [])]
    return []


def can_do(component: dict[str, Any], command: str) -> bool:
    """Return if a link can do this to an entity, and undo it if it has to."""
    action = ACTION.fullmatch(command)
    if not action:
        return False
    plain, known = action["command"], commands_for(component)
    if brightness := BRIGHTNESS.fullmatch(plain):
        if "BRIGHTER" not in known or not 1 <= int(brightness[1]) <= 255:
            return False
        plain = "ON"
    if plain not in known:
        return False
    return action["seconds"] is None or (
        plain in CAN_END and int(action["seconds"]) <= MAX_SECONDS
    )


def event_types(component: dict[str, Any]) -> list[str]:
    """Return the events of an entity that can start a link."""
    types = component.get("event_types") if component.get("platform") == "event" else None
    if not isinstance(types, list):
        return []
    return [t for t in types if isinstance(t, str) and t and "\n" not in t]


def trigger_kind(component: dict[str, Any]) -> str | None:
    """Return what of an entity can start a link: an event, a state or a value."""
    if component.get("entity_category"):
        return None
    match component.get("platform"):
        case "event":
            return "event" if event_types(component) else None
        case "binary_sensor":
            return "state"
        # A text has neither
        case "sensor" if component.get("unit_of_measurement") or component.get("state_class"):
            return "value"
    return None


def can_start(component: dict[str, Any], when: str) -> bool:
    """Return if this can happen to an entity."""
    match trigger_kind(component):
        case "event":
            return when in event_types(component)
        case "state":
            return when in ("on", "off")
        case "value" if limits := LIMITS.fullmatch(when):
            begin, end = float(limits["begin"]), float(limits["end"])
            return end <= begin if limits["side"] == "above" else end >= begin
    return False


def needs_version(link: Link, trigger: dict[str, Any]) -> int:
    """Return the links_version that a bridge needs for a link."""
    is_old = trigger_kind(trigger) == "event" and "+" not in link.command
    return 1 if is_old and link.command not in CAN_DIM else 2
