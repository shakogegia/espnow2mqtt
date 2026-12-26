"""What a bridge does by itself after an event, so that it works without Home Assistant.

The list is a retained message on a topic of the bridge, one line per link. The bridge checks it
again, and lib/espnow2mqtt/src/espnow2mqtt/links.h has the same rules.
"""

from collections.abc import Iterable
from dataclasses import dataclass, replace
import re
from typing import Any, Final

FORMAT: Final = "e2m-links-1"
LINE = re.compile(
    r"(?P<source>[0-9a-f]{12}) (?P<key_mark>[0-9a-f]{16}) (?P<event>\S+)"
    r" (?P<target>[0-9a-f]{12}) (?P<control>\S+) (?P<command>\S+) (?P<event_type>.+)"
)

DOORS = ("door", "garage", "gate")


@dataclass(frozen=True)
class Link:
    """An event of one device that sets a control of another one."""

    source: str
    key_mark: str  # of the source, so that it is not for whatever pairs under its address later
    event: str
    event_type: str
    target: str
    control: str
    command: str

    def same_place(self, other: "Link") -> bool:
        """Return if both are for one event and one control, whatever they do to it."""
        return replace(self, command="") == replace(other, command="")


def parse_links(text: str) -> list[Link]:
    """Return the links in a message. Leaves out what it can't read."""
    head, *lines = text.split("\n")
    if head != FORMAT:
        return []
    return [Link(**found.groupdict()) for line in lines if (found := LINE.fullmatch(line))]


def links_text(links: Iterable[Link]) -> str:
    """Return the message with these links. An empty list is a message too."""
    lines = [
        f"{k.source} {k.key_mark} {k.event} {k.target} {k.control} {k.command} {k.event_type}"
        for k in links
    ]
    return "\n".join([FORMAT, *lines])


def commands_for(component: dict[str, Any]) -> list[str]:
    """Return what a link can do to an entity. Nothing for a lock, a door or a setting."""
    if component.get("entity_category") == "config":
        return []
    match component.get("platform"):
        case "light" | "switch" | "fan" | "siren" | "humidifier":
            return ["TOGGLE", "ON", "OFF"]
        case "cover" if component.get("device_class") not in DOORS:
            # Null says that it can't stop
            can_stop = component.get("payload_stop", "STOP") is not None
            return ["OPEN", "CLOSE", *(["STOP"] if can_stop else [])]
    return []


def event_types(component: dict[str, Any]) -> list[str]:
    """Return the events of an entity that can start a link."""
    types = component.get("event_types") if component.get("platform") == "event" else None
    if not isinstance(types, list):
        return []
    return [t for t in types if isinstance(t, str) and t and "\n" not in t]
