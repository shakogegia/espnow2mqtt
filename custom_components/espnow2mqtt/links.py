"""What a bridge does by itself after an event or a measurement, without Home Assistant.

The list is a retained message on a topic of the bridge, one line per link. The bridge checks it
again, and lib/espnow2mqtt/src/espnow2mqtt/links.h has the same rules.
"""

from collections.abc import Iterable
from dataclasses import dataclass, replace
from datetime import UTC, datetime, tzinfo
import re
from typing import Any, Final

FORMAT: Final = "e2m-links-1"
NUMBER = r"-?[0-9]+(?:\.[0-9]+)?"
CLOCK = r"(?:[01][0-9]|2[0-3]):[0-5][0-9]"
# What has to be true when something starts a link
ONLY_IF = (
    rf"time {CLOCK} {CLOCK}|[0-9a-f]{{12}} [a-z0-9_]+ (?:on|off|above {NUMBER}|below {NUMBER})"
)
# A bridge that doesn't know what is behind the bar takes it for a part of what starts the link,
# and then nothing does
LINE = re.compile(
    r"(?P<source>[0-9a-f]{12}) (?P<key_mark>[0-9a-f]{16}) (?P<trigger>\S+)"
    r" (?P<target>[0-9a-f]{12}) (?P<control>\S+) (?P<command>\S+) (?P<when>.+?)"
    rf"(?: \| if (?P<only_if>{ONLY_IF}))?"
)
LIMITS = re.compile(rf"(?P<side>above|below) (?P<begin>{NUMBER}) (?P<end>{NUMBER})")
# With the seconds until the bridge undoes it
ACTION = re.compile(r"(?P<command>.+?)(?:\+(?P<seconds>[0-9]{1,5}))?")
MAX_SECONDS = 24 * 60 * 60
# What a bridge says after a link: a word, and the line of the link
RESULT = re.compile(r"(?P<result>[A-Za-z_]+) (?P<line>.+)")
# The words for a link that did what it is for, or that had nothing to do. "unmet" says that its
# condition was not true. "waits" is for a device that doesn't listen now, and every other word
# is why the bridge could not do it.
RAN: Final = ("ran", "back", "nothing", "unmet")
# The bridge says what a link did, and runs one for the page
RESULTS_VERSION: Final = 4
# The bridge looks at something before it runs a link, and at the clock on the wall
ONLY_IF_VERSION: Final = 5

DOORS = ("door", "garage", "gate")
CAN_END = ("ON", "OFF", "OPEN", "CLOSE")
CAN_DIM = ("BRIGHTER", "DARKER")
# Of a cover: open, stop, close and stop, one after the other
NEXT = "NEXT"
# A value in a command, such as the 51 in ON,brightness=51. A color is rrggbb
VALUE = re.compile(r"(?P<name>[a-z_]+)=(?P<value>[0-9]{1,5}|[0-9a-f]{6})")
MAX_COLOR = 0xFFFFFF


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
    only_if: str = ""  # "a10203040506 lux below 40", "a10203040506 light on", "time 22:00 06:00"

    def same_place(self, other: "Link") -> bool:
        """Return if both are for the same trigger and control, whatever they do to it.

        Two that need something else can share them, such as a bright light in the evening and a
        dim one at night. But one that always runs would run with every other one.
        """
        if self.only_if and other.only_if and self.only_if != other.only_if:
            return False
        mine, others = (
            replace(link, key_mark="", command="", only_if="") for link in (self, other)
        )
        return mine == others

    @property
    def looks_at(self) -> str | None:
        """Return the MAC address of the device that the condition is about."""
        device = self.only_if.partition(" ")[0]
        return device if device and device != "time" else None

    def replace_device(self, old: str, new: str, key_mark: str | None) -> "Link":
        """Return the same link with another device in place of one."""
        link = self
        if key_mark and link.source == old:
            link = replace(link, source=new, key_mark=key_mark)
        if link.target == old:
            link = replace(link, target=new)
        if link.looks_at == old:
            link = replace(link, only_if=f"{new}{link.only_if[len(old) :]}")
        return link


def parse_links(text: str) -> list[Link]:
    """Return the links in a message. Leaves out what it can't read."""
    head, *lines = text.split("\n")
    if head != FORMAT:
        return []
    return [link for line in lines if (link := parse_link(line))]


def parse_link(line: str) -> Link | None:
    """Return the link in a line of the message."""
    found = LINE.fullmatch(line)
    return Link(**found.groupdict(default="")) if found else None


def link_line(k: Link) -> str:
    """Return the line of a link in the message."""
    line = f"{k.source} {k.key_mark} {k.trigger} {k.target} {k.control} {k.command} {k.when}"
    return f"{line} | if {k.only_if}" if k.only_if else line


def links_text(links: Iterable[Link]) -> str:
    """Return the message with these links. An empty list is a message too."""
    return "\n".join([FORMAT, *(link_line(link) for link in links)])


def parse_result(text: str) -> tuple[str, Link] | None:
    """Return what a bridge says that a link did, and the link."""
    if (found := RESULT.fullmatch(text)) and (link := parse_link(found["line"])):
        return found["result"], link
    return None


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
            return ["OPEN", "CLOSE", *(["STOP"] if can_stop else []), NEXT]
    return []


def values_for(component: dict[str, Any]) -> dict[str, list[int]]:
    """Return what a command of a link can set, each with its lowest and its highest value.

    The brightness and a color go with ON, and so does the speed of a fan. A position is a
    command of its own.
    """

    def whole(key: str, usual: int) -> int:
        number = component.get(key)
        return int(number) if isinstance(number, (int, float)) else usual

    values: dict[str, list[int]] = {}
    match component.get("platform") if commands_for(component) else None:
        case "light":
            if "brightness_template" in component:
                values["brightness"] = [1, 255]
            if "color_temp_template" in component:
                # In mireds, as the device counts
                values["color_temp"] = [whole("min_mireds", 153), whole("max_mireds", 500)]
            if "red_template" in component:
                values["color"] = [0, MAX_COLOR]
        case "fan" if "percentage_command_topic" in component:
            values["speed"] = [1, whole("speed_range_max", 100)]
        case "cover" if "set_position_topic" in component:
            values["position"] = [0, 100]
    return values


def can_do(component: dict[str, Any], command: str) -> bool:
    """Return if a link can do this to an entity, and undo it if it has to."""
    action = ACTION.fullmatch(command)
    if not action:
        return False
    plain, *more = action["command"].split(",")
    if "=" in plain:
        plain, more = "", [plain, *more]
    allowed, wanted = values_for(component), dict[str, int]()
    for part in more:
        value = VALUE.fullmatch(part)
        if not value or value["name"] in wanted or value["name"] not in allowed:
            return False
        is_color = value["name"] == "color"
        if is_color != (len(value["value"]) == 6):
            return False
        lowest, highest = allowed[value["name"]]
        wanted[value["name"]] = number = int(value["value"], 16 if is_color else 10)
        if not lowest <= number <= highest:
            return False
    if "position" in wanted:
        # It moves there, and nothing undoes that
        return not plain and len(wanted) == 1 and action["seconds"] is None
    if {"color", "color_temp"} <= wanted.keys() or (wanted and plain != "ON"):
        return False
    if plain not in commands_for(component):
        return False
    # A toggle with an end turns it on for that time, or off at once
    return action["seconds"] is None or (
        plain in (*CAN_END, "TOGGLE") and int(action["seconds"]) <= MAX_SECONDS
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


def check_kind(component: dict[str, Any]) -> str | None:
    """Return what of an entity a condition can look at: if it is on, or its value.

    A setting counts too, such as a switch that is on while there are guests.
    """
    match component.get("platform"):
        case "light" | "switch" | "fan" | "siren" | "humidifier":
            return "state"
        case "sensor" | "binary_sensor":
            kind = trigger_kind(component)
            return kind if kind in ("state", "value") else None
    return None


def can_check(only_if: str, component: dict[str, Any]) -> bool:
    """Return if a condition makes sense. The component is that of its entity, if it has one."""
    if not re.fullmatch(ONLY_IF, only_if):
        return False
    first, *words = only_if.split(" ")
    if first == "time":
        return words[0] != words[1]
    return check_kind(component) == ("state" if words[1] in ("on", "off") else "value")


def needs_version(link: Link, trigger: dict[str, Any]) -> int:
    """Return the links_version that a bridge needs for a link."""
    if link.only_if:
        return ONLY_IF_VERSION
    if link.command == NEXT or link.command.startswith("TOGGLE+"):
        return 3
    is_old = trigger_kind(trigger) == "event" and "+" not in link.command
    return 1 if is_old and link.command not in CAN_DIM else 2


def local_time(now: int, zone: tzinfo) -> str:
    """Return what a bridge has to add to the time in UTC for the clock on the wall, in seconds.

    If that changes in the next half year, the time of the change and the new seconds follow, so
    that a bridge without Home Assistant goes along.
    """

    def offset(seconds: int) -> int:
        difference = datetime.fromtimestamp(seconds, UTC).astimezone(zone).utcoffset()
        return round(difference.total_seconds()) if difference else 0

    day = 24 * 60 * 60
    before = offset(now)
    after = next((t for t in range(now + day, now + 200 * day, day) if offset(t) != before), None)
    if after is None:
        return str(before)
    first, last = after - day, after
    while last - first > 1:
        middle = (first + last) // 2
        if offset(middle) == before:
            first = middle
        else:
            last = middle
    return f"{before} {last} {offset(last)}"
