"""The links of each bridge: what it does by itself, what is turned off, and what each link did last.

links.py has the format of a link and its rules. This part keeps the lists of the bridges, changes
them for the page, and remembers the links that are turned off, which the bridges never hear of.
"""

import asyncio
from collections.abc import Callable, Coroutine
from datetime import datetime
from functools import wraps
from typing import Any, Concatenate

from homeassistant.components import mqtt
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.storage import Store
from homeassistant.util import dt as dt_util

from .approvals import Approvals
from .const import DOMAIN
from .errors import error, need_mqtt
from .links import (
    RAN,
    RESULTS_VERSION,
    Link,
    can_check,
    can_do,
    can_start,
    link_line,
    links_text,
    needs_version,
    parse_links,
)
from .model import Bridge, Device

MAX_PAUSED_LINKS = 64  # of a bridge, before those of forgotten devices go
MAX_LIST = 8000  # characters, because a bridge on a USB cable takes no message over 8 KB
TRY_TIMEOUT = 5  # seconds for a bridge to say what a link did


def stored_paused_links(hass: HomeAssistant) -> Store[dict[str, str]]:
    """Return the file with the links that are turned off, as the bridge's list of each bridge."""
    return Store(hass, 1, f"{DOMAIN}.paused_links")


def _one_at_a_time[**P](
    change: Callable[Concatenate[DirectControl, P], Coroutine[Any, Any, None]],
) -> Callable[Concatenate[DirectControl, P], Coroutine[Any, Any, None]]:
    """Let a change of the direct control wait for the one before it, which still writes its file."""

    @wraps(change)
    async def wait_and_change(self: DirectControl, *args: P.args, **kwargs: P.kwargs) -> None:
        async with self._lock:
            await change(self, *args, **kwargs)

    return wait_and_change


class DirectControl:
    """Keeps the links of the bridges, and those that somebody turned off."""

    def __init__(
        self,
        hass: HomeAssistant,
        bridges: dict[str, Bridge],
        devices: dict[str, Device],
        approvals: Approvals,
        bridge_of: Callable[[str], Bridge],
        log: Callable[..., None],
        changed: Callable[[], None],
    ) -> None:
        """Take what the hub knows.

        "bridges" are by their name and "devices" by their MAC address. "bridge_of" returns the
        bridge with a name, also if nothing was heard of it yet. "log" adds an entry to the
        activity, as the hub's own. Call "changed" when the page has something new to show.
        """
        self._hass = hass
        self._bridges = bridges
        self._devices = devices
        self._approvals = approvals
        self._bridge_of = bridge_of
        self._log = log
        self._changed = changed
        # What each bridge last said about a link, and who waits for it to say more
        self._results: dict[tuple[str, Link], tuple[str, datetime]] = {}
        self._waiters: dict[tuple[str, Link], list[asyncio.Future[str]]] = {}
        self._sent: dict[str, list[str]] = {}  # what the broker hasn't returned yet
        # The links that the user turned off, by the name of the bridge. The bridge never
        # hears of them, so they are also off after its restart.
        self._paused: dict[str, list[Link]] = {}
        self._paused_store = stored_paused_links(hass)
        self._paused_unsaved = False
        self._lock = asyncio.Lock()

    async def async_start(self) -> None:
        """Load the links that are turned off."""
        for name, text in (await self._paused_store.async_load() or {}).items():
            self._paused[name] = parse_links(text)

    async def async_save(self) -> None:
        """Write what is off to its file, if that has changed since it was written."""
        if not self._paused_unsaved:
            return
        # Before the file, so that a change during the writing is written after it
        self._paused_unsaved = False
        try:
            await self._paused_store.async_save(
                {name: links_text(links) for name, links in self._paused.items() if links}
            )
        except BaseException:
            self._paused_unsaved = True
            raise

    # What the page shows

    def snapshot(self, bridge: Bridge) -> list[dict[str, Any]]:
        """Return the links of a bridge, ready for JSON: those that it has, then those that are off."""
        return [
            self._link_snapshot(link, bridge.name, paused=paused)
            for paused, links in enumerate((bridge.links, self._paused_now(bridge)))
            for link in links
            if self._has_devices(link)
        ]

    def _link_snapshot(self, link: Link, bridge: str, *, paused: bool) -> dict[str, Any]:
        mark = self._approvals.key_mark(link.source)
        # The bridge ignores it then, until the user says that it is still the same device
        new_key = mark is not None and mark != link.key_mark
        last = None if paused else self._results.get((bridge, link))
        return {
            **{k: v for k, v in vars(link).items() if k != "key_mark"},
            "new_key": new_key,
            "works": not new_key and self._works(link, bridge),
            "paused": bool(paused),
            # What the bridge last did with it, since Home Assistant started
            "last": last and {"result": last[0], "at": last[1].isoformat()},
        }

    # What the page does

    @_one_at_a_time
    async def async_change(
        self,
        name: str,
        remove: list[dict[str, str]],
        add: list[dict[str, str]],
        *,
        paused: bool = False,
    ) -> None:
        """Change what a bridge does by itself, in one go.

        A link that is added is for the key that its device has now. One that is paused stays
        here, and the bridge gets it when somebody adds it again without that.
        """
        need_mqtt(self._hass)
        bridge = self._bridges.get(name)
        if bridge is None:
            raise error("unknown_bridge")

        unwanted = [{"only_if": "", **fields} for fields in remove]

        def link_of(fields: dict[str, str]) -> Link:
            mark = self._approvals.key_mark(fields["source"])
            if not mark or not bridge.health.get("max_links"):
                raise error("links_unsupported")
            return Link(key_mark=mark, **fields)

        def kept(links: list[Link]) -> list[Link]:
            return [
                link
                for link in links
                if {k: v for k, v in vars(link).items() if k != "key_mark"} not in unwanted
            ]

        links, waiting = kept(bridge.links), kept(self._paused_now(bridge))
        for link in map(link_of, add):
            if not self._works(link, name):
                raise error("invalid_link")
            trigger = self._devices[link.source].components[link.trigger]
            if needs_version(link, trigger) > bridge.health.get("links_version", 1):
                raise error("links_unsupported")
            links = [other for other in links if not other.same_place(link)]
            waiting = [other for other in waiting if not other.same_place(link)]
            (waiting if paused else links).append(link)
        if add and len(links) > bridge.health["max_links"]:
            links = [link for link in links if self._has_devices(link)]
        if add and len(links) > bridge.health["max_links"]:
            raise error("too_many_links", max=str(bridge.health["max_links"]))
        if add and len(links_text(links)) > MAX_LIST:
            raise error("too_many_links", max=str(len(bridge.links)))
        # What is turned off is in the file before the bridge loses it, and what is turned on
        # leaves the file after the bridge has it. So nothing is lost if the broker fails.
        turned_on = [
            link
            for link in self._paused.get(name, [])
            if link not in waiting and any(other.same_place(link) for other in links)
        ]
        before = bridge.links
        self._set_paused(name, waiting + turned_on)
        await self.async_save()
        try:
            await self._async_publish(bridge, links)
        except HomeAssistantError:
            # The bridge still has its old list, unless somebody changed it meanwhile
            if bridge.links is links:
                bridge.links = before
                self._changed()
            raise
        self._set_paused(name, waiting)
        await self.async_save()

    async def async_try(self, name: str, wanted: list[dict[str, str]]) -> list[str]:
        """Let a bridge do now what it does after a press, and return what it says about each.

        The bridge does it as if the button was pressed, so the time until it sets something
        back runs, and a light that is on already stays on.
        """
        need_mqtt(self._hass)
        bridge = self._bridges.get(name)
        if bridge is None:
            raise error("unknown_bridge")
        if bridge.health.get("links_version", 1) < RESULTS_VERSION:
            raise error("links_unsupported")
        links = []
        for row in wanted:
            mark = self._approvals.key_mark(row["source"])
            link = Link(key_mark=mark or "", **row)
            if link not in bridge.links:
                raise error("unknown_link")
            links.append(link)
        loop = self._hass.loop
        waiters = [loop.create_future() for _ in links]
        for link, waiter in zip(links, waiters, strict=True):
            self._waiters.setdefault((name, link), []).append(waiter)
            await mqtt.async_publish(
                self._hass, f"{DOMAIN}/{name}/set/try_link", link_line(link), 1
            )
        await asyncio.wait(waiters, timeout=TRY_TIMEOUT)
        for link, waiter in zip(links, waiters, strict=True):
            if waiter.done():
                continue
            waiter.cancel()
            others = self._waiters.get((name, link), [])
            if waiter in others:
                others.remove(waiter)
            if not others:
                self._waiters.pop((name, link), None)
        return [waiter.result() if not waiter.cancelled() else "no_answer" for waiter in waiters]

    @_one_at_a_time
    async def async_move(self, mac: str, by: str) -> None:
        """Give the links of a device to the one that replaces it."""
        if by not in self._devices:
            raise error("unknown_device", mac=by)
        name = self._devices[by].bridge
        bridge = self._bridge_of(name)
        mark = self._approvals.key_mark(by)

        def moved_to_new(old: list[Link]) -> list[Link]:
            links: list[Link] = []
            for link in old:
                moved = link.replace_device(mac, by, mark)
                if moved is not link and not self._works(moved, name):
                    continue
                if not any(other.same_place(moved) for other in links):
                    links.append(moved)
            return links

        links = moved_to_new(bridge.links)
        # The bridge goes on with what it does, also if the other device had that turned off
        paused = [
            link
            for link in moved_to_new(self._paused.get(name, []))
            if not any(other.same_place(link) for other in links)
        ]
        self._set_paused(name, paused)
        await self.async_save()
        if links != bridge.links:
            await self._async_publish(bridge, links)

    @_one_at_a_time
    async def async_follow(self, mac: str) -> None:
        """Take the links of a device to the bridge that it has now.

        A link with another device on the old bridge stays there and waits, for that one to
        follow or for this one to come back.
        """
        device = self._devices.get(mac)
        new = self._bridges.get(device.bridge) if device else None
        if new is None:
            return

        def follows(link: Link) -> bool:
            if mac not in (link.source, link.target, link.looks_at) or not self._works(
                link, new.name
            ):
                return False
            trigger = self._devices[link.source].components[link.trigger]
            return (
                link.key_mark == self._approvals.key_mark(link.source)
                and needs_version(link, trigger) <= new.health.get("links_version", 1)
                and not any(
                    other.same_place(link)
                    for other in (*new.links, *self._paused.get(new.name, []))
                )
            )

        for old in list(self._bridges.values()):
            if old is new:
                continue
            room = max(0, new.health.get("max_links", 0) - len(new.links))
            links = [link for link in old.links if follows(link)][:room]
            paused = [link for link in self._paused.get(old.name, []) if follows(link)]
            if not links and not paused:
                continue
            # The new bridge gets them first, so that nothing is lost if the broker fails
            self._set_paused(new.name, [*self._paused.get(new.name, []), *paused])
            self._set_paused(
                old.name, [link for link in self._paused.get(old.name, []) if link not in paused]
            )
            await self.async_save()
            if links:
                await self._async_publish(new, [*new.links, *links])
                await self._async_publish(old, [link for link in old.links if link not in links])

    async def async_forget_bridge(self, name: str) -> None:
        """Drop the links that are turned off of a bridge that is gone."""
        self._set_paused(name, [])
        await self.async_save()

    def _paused_now(self, bridge: Bridge) -> list[Link]:
        """Return the links of a bridge that are off, without those that it runs after all."""
        return [
            link
            for link in self._paused.get(bridge.name, [])
            if not any(other.same_place(link) for other in bridge.links)
        ]

    def _set_paused(self, name: str, links: list[Link]) -> None:
        # Only those of forgotten devices can pile up, because the page doesn't show them
        if len(links) > MAX_PAUSED_LINKS:
            links = [link for link in links if self._has_devices(link)]
        if links != self._paused.get(name, []):
            self._paused[name] = links
            self._paused_unsaved = True
            self._changed()

    async def _async_publish(self, bridge: Bridge, links: list[Link]) -> None:
        # At once, because the next change can come before the broker returns this one
        bridge.links = links
        self._changed()
        text = links_text(links)
        sent = self._sent.setdefault(bridge.name, [])
        sent.append(text)
        try:
            await mqtt.async_publish(
                self._hass, f"{DOMAIN}/{bridge.name}/links", text, 1, retain=True
            )
        except HomeAssistantError:
            if text in sent:
                sent.remove(text)
            raise

    def _has_devices(self, link: Link) -> bool:
        """Return if both are paired. A link waits for one that was forgotten, unseen."""
        return link.source in self._devices and link.target in self._devices

    def _works(self, link: Link, bridge: str) -> bool:
        """Return if all of its devices have this bridge and what the link needs."""
        source, target = self._devices.get(link.source), self._devices.get(link.target)
        if not source or not target or source.bridge != bridge or target.bridge != bridge:
            return False
        if link.only_if:
            other = self._devices.get(link.looks_at) if link.looks_at else None
            if link.looks_at and (other is None or other.bridge != bridge):
                return False
            key = link.only_if.split(" ")[1]
            if not can_check(link.only_if, other.components.get(key, {}) if other else {}):
                return False
        return can_start(source.components.get(link.trigger, {}), link.when) and can_do(
            target.components.get(link.control, {}), link.command
        )

    # What arrives

    def is_older_list(self, name: str, msg: mqtt.ReceiveMessage) -> bool:
        """Return if the broker returns a list of links that a newer one of ours follows."""
        sent, text = self._sent.get(name, []), str(msg.payload)
        if msg.retain or text not in sent:  # what the broker has now, or somebody else's
            sent.clear()
            return False
        del sent[: sent.index(text) + 1]
        return bool(sent)

    def on_links(self, bridge: Bridge, links: list[Link]) -> None:
        """Take the list that a bridge has now, and forget what it said about the links that left."""
        bridge.links = links
        for of, link in list(self._results):
            if of == bridge.name and link not in links:
                del self._results[of, link]

    def on_result(self, bridge: Bridge, result: str, link: Link) -> None:
        """Take what a bridge says that a link did."""
        name = bridge.name
        for waiter in self._waiters.pop((name, link), []):
            if not waiter.done():
                waiter.set_result(result)
        if link not in bridge.links:
            return
        before = self._results.get((name, link))
        self._results[name, link] = (result, dt_util.utcnow())
        # Once, and not after every motion
        if result not in RAN and (before is None or before[0] != result):
            target = self._devices.get(link.target)
            control = target.components.get(link.control, {}) if target else {}
            called = control.get("name")
            self._log(
                "link_failed",
                device=link.target,
                bridge=name,
                detail=(called if isinstance(called, str) else "") or link.control,
                message=result,
            )
