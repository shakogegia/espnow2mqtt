"""What the hub knows of bridges and devices.

The hub fills these from what the bridges say on MQTT. The page and the other parts read them.
"""

from dataclasses import dataclass, field
from datetime import datetime
from itertools import pairwise
from statistics import median_low
from typing import Any

from homeassistant.util import dt as dt_util
from homeassistant.util.json import json_loads_object

from .links import Link

LOSSY_AFTER = 1800  # seconds. Somebody can be moving the device, or the Wi-Fi is busy for a while
KEPT_GAPS = 10
KEPT_WAKES = 10
# If a device is awake for this much longer or shorter so many times in a row, it is its new usual
OTHER_WAKES = 3
OTHER_WAKE = 1.5
GAPS_ALIKE = 5  # of those, so that a door that opens in between doesn't matter
# A bridge says the average of the last wakes, which are at most 16. If they took less than an hour
# in all, somebody may just have tried the button or the contact that wakes the device.
QUICK_WAKES = 3600 // 16  # seconds for each
# How often a device wakes is an average over the last days, from its totals at some moments
TOTALS_APART = 6 * 3600
TOTALS_LAST = 7 * 86400
TOTALS_NEEDED = 86400


def integer(value: Any) -> int | None:
    """Return a whole number of a message as it is, and nothing for anything else."""
    return value if isinstance(value, int) and not isinstance(value, bool) else None


def json_object(payload: Any) -> dict[str, Any]:
    """Return the JSON object of a message, or an empty one if it is something else.

    Unlike Python's own, it takes nothing that Home Assistant can't send to the page.
    """
    try:
        return json_loads_object(payload)
    except ValueError:
        return {}


@dataclass
class Contact:
    """The last time that a device was heard. Home Assistant remembers it over a restart."""

    last_seen: str | None = None
    rssi: int | None = None
    loss: int | None = None
    route: str | None = None  # the name of a relay, or Bridge
    relay: str | None = None  # its MAC address, if the bridge says it
    relays: int | None = None  # how many its packet passed, if the bridge says it
    first_relay: str | None = None  # the MAC address of the other one, if there are two
    relay_rssi: int | None = None  # how well the relay, or the first of two, hears it
    is_relay: bool = False  # it passes on the packets of others itself, remembered over restarts
    long_range: bool = False  # it reaches the bridge itself, in Long Range mode
    choice_failed: bool = False  # the connection that the user chose doesn't work now
    problem: str = ""  # why the bridge can't show what the device has now
    awake: bool = False  # it never sleeps
    awake_ms: int | None = None  # one that sleeps, for each time that it wakes
    awake_times: list[int] = field(default_factory=list)  # the same for its last wakes
    wakes_every: int | None = None  # seconds, for its last few wakes
    # A time, and how often it had woken by then and for how long in all, in ms, since it got power
    totals: list[list[int]] = field(default_factory=list)
    # What its user says about it, see Hub.set_battery()
    battery: dict[str, int | str] | None = None
    quiet: bool = False  # it should have reported since
    # It takes over from the device that it was on Wi-Fi, once that is gone from ESPHome
    replaces_old: bool = False
    gaps: list[int] = field(default_factory=list)  # seconds between its last reports
    timer: int | None = None  # the last interval that was known
    low_battery: bool = False
    lossy_since: str | None = None  # every report since then came with a high packet loss

    def forget_signal(self) -> None:
        """Forget how its bridge heard it, because it has another bridge now."""
        self.rssi = self.loss = self.route = self.relay = self.relays = None
        self.first_relay = self.relay_rssi = self.lossy_since = None
        self.long_range = self.choice_failed = False

    @property
    def is_lossy(self) -> bool:
        """Return if the packet loss has been high for long, and not just in a bad moment."""
        if not self.lossy_since or not self.last_seen:
            return False
        lasted = datetime.fromisoformat(self.last_seen) - datetime.fromisoformat(self.lossy_since)
        return lasted.total_seconds() >= LOSSY_AFTER

    @property
    def interval(self) -> int | None:
        """The seconds between its reports, if it has a timer for them."""
        for gap in sorted(self.gaps, reverse=True):
            if sum(abs(other - gap) <= gap / 10 for other in self.gaps) >= GAPS_ALIKE:
                return gap
        return None

    def add_gap(self, seconds: int) -> None:
        """Take the time between two reports."""
        self.gaps = [*self.gaps, seconds][-KEPT_GAPS:]
        if (now := self.interval) is None:
            return
        if self.timer and abs(now - self.timer) > self.timer / 4:
            # Somebody set another time to sleep, so the days before say nothing about the next ones
            self.totals = self.totals[-1:]
        self.timer = now

    def add_total(self, now: int, wakes: int, awake_ms: int) -> bool:
        """Take how often it has woken since it got power, and for how long in all.

        Returns if that is news.
        """
        if self.totals:
            _, wakes_before, awake_before = self.totals[-1]
            if wakes == wakes_before:
                return False  # The bridge says it again, but the device said it earlier
            if wakes < wakes_before or awake_ms < awake_before:
                self._go_on_from(now, wakes, awake_ms)
                return True
        if len(self.totals) > 1 and self.totals[-1][0] - self.totals[-2][0] < TOTALS_APART:
            self.totals.pop()
        self.totals.append([now, wakes, awake_ms])
        while len(self.totals) > 3 and self.totals[2][0] <= now - TOTALS_LAST:
            del self.totals[0]
        return True

    def _go_on_from(self, now: int, wakes: int, awake_ms: int) -> None:
        """Take that it counts from zero again, after an update, a reset or with another battery.

        It wakes as before, so what is known stays. The time in between doesn't count, because
        nobody knows how long it was off.
        """
        last, last_wakes, last_awake_ms = self.totals[-1]
        self.totals = [
            [time + now - last, count + wakes - last_wakes, awake + awake_ms - last_awake_ms]
            for time, count, awake in self.totals
        ]

    def add_wake(self, awake_ms: int) -> None:
        """Take how long it was awake the last time."""
        _, usual = self.usual_wakes
        self.awake_times = [*self.awake_times, awake_ms][-KEPT_WAKES:]
        last = self.awake_times[-OTHER_WAKES:]
        if not usual or len(last) < OTHER_WAKES:
            return
        if min(last) > usual * OTHER_WAKE or max(last) < usual / OTHER_WAKE:
            # Such as with other firmware, so the days before say nothing about the next ones
            self.awake_times = last
            self.totals = self.totals[-1:]

    @property
    def _average_wakes(self) -> tuple[int, int] | None:
        """The same as usual_wakes over the last days, once the device has run for long enough."""
        if len(self.totals) > 2:
            # Not from the first one, because people try a device when they have just set it up
            begin, wakes, _ = self.totals[1]
            end, all_wakes, _ = self.totals[-1]
            if end - begin >= TOTALS_NEEDED:
                return round((end - begin) / (all_wakes - wakes)), self._average_awake
        return None

    @property
    def _average_awake(self) -> int:
        """How long each wake takes in ms over the last days, without the worst part of them.

        A search for a bridge that is off, or an update that fails, can take longer than all other
        wakes of a day, and says nothing about the next ones.
        """
        parts = [
            (awake_ms - awake_before, wakes - wakes_before)
            for (_, wakes_before, awake_before), (_, wakes, awake_ms) in pairwise(self.totals[1:])
        ]
        if len(parts) > 1:
            parts.remove(max(parts, key=lambda part: part[0] / part[1]))
        return round(sum(awake for awake, _ in parts) / sum(count for _, count in parts))

    @property
    def learns_wakes(self) -> bool:
        """Return if there will be an average in one or two days. Older firmware never has one."""
        return bool(self.totals) and self._average_wakes is None

    @property
    def usual_wakes(self) -> tuple[int | None, int | None]:
        """The seconds between two wakes, and how long each takes in ms, as far as it is clear."""
        if average := self._average_wakes:
            return average
        every = self.wakes_every if (self.wakes_every or 0) >= QUICK_WAKES else None
        # One wake takes longer than another, for example if a packet gets lost. Of two, the shorter
        # one is the usual one.
        awake = median_low(self.awake_times) if self.awake_times else self.awake_ms
        return self.interval or every, awake


@dataclass
class Device:
    """A paired device, as its discovery message describes it."""

    mac: str
    bridge: str
    name: str
    model: str
    sw_version: str  # of its own firmware
    library: str  # the version of espnow2mqtt in it, or empty if it is too old to say it
    components: dict[str, dict[str, Any]]

    @property
    def expire_after(self) -> int | None:
        """The seconds after which a silent device counts as gone, if it says so."""
        times = [integer(c.get("expire_after")) for c in self.components.values()]
        return min((time for time in times if time and time > 0), default=None)

    @property
    def comes_and_goes(self) -> bool:
        """Whether the bridge says if it is home. Then its silence is no problem."""
        return any(c.get("platform") == "device_tracker" for c in self.components.values())


@dataclass
class Update:
    """The firmware of a device that takes updates through the bridge."""

    installed: str
    latest: str
    in_progress: bool
    percent: int | None  # none until the download starts, and 100 while the device restarts
    problem: str  # why the last try failed
    product: str  # which firmware fits, or empty if the bridge is too old to say it


@dataclass
class Download:
    """The last time that a device got a firmware from the bridge, from the start to the end."""

    started: datetime
    seconds: int | None = None
    # What the device says about it: the seconds that went into its flash and into waiting for
    # data, and how often packets got lost. The bridge adds how it sent it.
    report: dict[str, int] | None = None


@dataclass
class Pairing:
    """The last pairing on a bridge. The device is a MAC address."""

    status: str = "idle"  # open, paired, refused, timeout or cancelled
    device: str | None = None
    message: str | None = None
    ends_at: float | None = None  # on the event loop's clock


@dataclass
class Restore:
    """How a new bridge got the devices of an earlier one from the backup."""

    at: datetime
    done_at: datetime | None = None  # when the last device was back


@dataclass
class Bridge:
    """A bridge, under the name in its topics."""

    name: str
    online: bool = False
    since: datetime = field(default_factory=dt_util.utcnow)  # when it went online or offline
    offline_since: datetime | None = None  # if Home Assistant has seen it go
    restore: Restore | None = None
    has_code: bool = False
    pairing: Pairing = field(default_factory=Pairing)
    health: dict[str, Any] = field(default_factory=dict)
    backup: str = ""  # in the bridge's words
    backup_state: str = ""  # off, none, on, unreadable or failed
    led_pin: int | None = None  # if Home Assistant has set it
    led_inverted: bool = False
    led_color: bool = False
    antenna_low: list[int] = field(default_factory=list)  # its pins, by their level
    antenna_high: list[int] = field(default_factory=list)
    links: list[Link] = field(default_factory=list)
    # DIRECT or a relay, by the MAC address of a device. The others choose by themselves
    connections: dict[str, str] = field(default_factory=dict)
