"""Which Wi-Fi channel is good for a bridge on a USB or a network cable, which can choose its own.

The bridge hears the Wi-Fi networks around it. That says nothing about Zigbee, a microwave or a
board that sends badly on one channel, so what the devices experience counts more.
"""

from collections.abc import Iterable
from dataclasses import dataclass
from enum import StrEnum
import struct
from typing import Any, Protocol

SEPARATE = (1, 6, 11)  # they don't overlap, and every country allows them

EVERYWHERE = 11  # the highest channel that every country allows
HIGHEST = 13

# Where Wi-Fi normally stops at channel 11. These are the countries whose range in Linux's
# wireless-regdb ends at 2472 MHz, and Canada, which has the same strict limit above channel 13.
WITHOUT_12_AND_13 = frozenset((
    "AS", "BM", "CA", "DM", "DO", "FM", "GD", "GU", "HT", "MH", "MP", "NI", "PR", "PW", "UM", "US",
    "VI",
))  # fmt: skip

HIGH_LOSS = 20  # percent. Not the one in hub.py, which is when a single device has a problem
GOOD_SIGNAL = -70  # dBm. With less, the distance can be the cause. Also in the page

# Another channel has to be this much quieter, because every device has to look for the bridge
MUCH_QUIETER = 0.6


@dataclass(frozen=True)
class Load:
    """How busy a channel is, in the numbers of the bridge."""

    channel: int
    networks: int
    busy: int


class Experience(StrEnum):
    """How the devices get along with the channel of the bridge."""

    WORKS = "works"
    LOSSY = "lossy"
    SILENT = "silent"
    UNKNOWN = "unknown"


class MoreChannels(StrEnum):
    """If somebody can choose the channels 12 and 13, or why not. The page has a sentence for each."""

    ALLOWED = "allowed"
    COUNTRY = "country"
    NO_COUNTRY = "no_country"
    OLD_BRIDGE = "old_bridge"


class Contact(Protocol):
    """What is known about a device."""

    rssi: int | None
    loss: int | None
    relay: str | None
    route: str | None
    awake: bool
    quiet: bool


@dataclass(frozen=True)
class Suggestion:
    """A channel, and why. The page has a sentence for each reason."""

    channel: int
    reason: str


def parse_loads(data: bytes) -> list[Load]:
    """Read what the bridge says after it has listened."""
    whole = len(data) - len(data) % 4
    return [Load(*values) for values in struct.iter_unpack("<BBH", data[:whole])]


def loads_from(answer: dict[str, Any]) -> list[Load]:
    """Read the same from the answer of a bridge on a network cable."""
    rows = answer.get("channels")
    return [
        Load(*row)
        for row in (rows if isinstance(rows, list) else [])
        if isinstance(row, list) and len(row) == 3 and all(type(n) is int for n in row)
    ]


def more_channels(country: str | None, bridge_highest: int | None) -> MoreChannels:
    """Tell if a bridge can use 12 and 13 in this country. An older bridge doesn't say its highest."""
    if not country:
        return MoreChannels.NO_COUNTRY
    if country in WITHOUT_12_AND_13:
        return MoreChannels.COUNTRY
    if (bridge_highest or EVERYWHERE) < HIGHEST:
        return MoreChannels.OLD_BRIDGE
    return MoreChannels.ALLOWED


def experience(contacts: Iterable[Contact]) -> Experience:
    """Tell how well the channel works for the devices of a bridge."""
    contacts = list(contacts)
    heard = [c for c in contacts if not c.quiet and c.loss is not None]
    # Behind a relay, it can be the relay's place
    direct = [c for c in heard if not c.relay and c.route in (None, "", "Bridge")]
    good = sum(c.loss < HIGH_LOSS for c in direct)
    lossy = sum(
        c.loss >= HIGH_LOSS and c.rssi is not None and c.rssi >= GOOD_SIGNAL for c in direct
    )
    if lossy > good:
        return Experience.LOSSY
    if good:
        return Experience.WORKS
    awake = [c for c in contacts if c.awake]
    if awake and all(c.quiet for c in awake):
        return Experience.SILENT
    return Experience.UNKNOWN


def suggest(
    current: int,
    loads: list[Load],
    devices: Experience,
    *,
    has_devices: bool,
    failed: Iterable[int] = (),
) -> Suggestion | None:
    """Choose a channel. failed are those that didn't work for the devices before."""
    if devices is Experience.WORKS:
        return Suggestion(current, "works")
    fails_now = devices in (Experience.LOSSY, Experience.SILENT)
    known = {load.channel: load for load in loads}
    others = [known[c] for c in SEPARATE if c in known and c != current]
    # After all of them have failed, the quietest one gets another chance
    others = [load for load in others if load.channel not in failed] or others
    if not others:
        return None
    best = min(others, key=lambda load: load.busy)
    if fails_now:
        return Suggestion(best.channel, devices.value)
    if now := known.get(current):
        if now.busy <= best.busy:
            return Suggestion(current, "quietest")
        if has_devices and best.busy > now.busy * MUCH_QUIETER:
            return Suggestion(current, "similar")
    return Suggestion(best.channel, "quietest")
