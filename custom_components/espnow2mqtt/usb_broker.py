"""The MQTT connection of a bridge on a USB cable.

It is the connection of Home Assistant's MQTT integration, through the functions that this
integration has for others. So the bridge needs no login of its own, and reaches every broker that
Home Assistant reaches.

That connection has no last will for the bridge. If Home Assistant ends without a word, the hub
says "offline" for a bridge that isn't back after the next start.
"""

import asyncio
from collections.abc import Callable
from functools import partial
import logging

from homeassistant.components import mqtt
from homeassistant.core import CALLBACK_TYPE, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError

_LOGGER = logging.getLogger(__name__)

# Seconds until the broker should have a subscription. Home Assistant sends them in groups.
# After that, what the bridge publishes waits no longer.
SUBSCRIBE_TIMEOUT = 2.0


def _matches(subscription: str, topic: str) -> bool:
    """Tell if a topic is one of a subscription."""
    wanted, parts = subscription.split("/"), topic.split("/")
    if wanted[-1] == "#":
        return len(parts) >= len(wanted) - 1 and all(
            w in ("+", p) for w, p in zip(wanted[:-1], parts)
        )
    return len(wanted) == len(parts) and all(w in ("+", p) for w, p in zip(wanted, parts))


class Broker:
    """What one bridge publishes and subscribes to, until stop."""

    def __init__(
        self,
        hass: HomeAssistant,
        availability_topic: str,
        *,
        on_connected: Callable[[], None],
        on_disconnected: Callable[[], None],
        on_message: Callable[[str, bytes], None],
    ) -> None:
        """Call the functions in Home Assistant's event loop, and none of them after stop."""
        self._hass = hass
        self._availability_topic = availability_topic
        self._on_connected = on_connected
        self._on_disconnected = on_disconnected
        self._on_message = on_message
        self._connected = False
        self._stopped = False
        # What ends each subscription. It is None as long as Home Assistant hasn't made it.
        self._subscriptions: dict[str, CALLBACK_TYPE | None] = {}
        # What stops waiting for the broker, for each subscription that it doesn't have yet
        self._pending: dict[str, CALLBACK_TYPE] = {}
        # What the bridge published in between, in its order
        self._held: list[tuple[str, bytes, bool]] = []
        self._give_up: asyncio.TimerHandle | None = None
        self._unfollow: CALLBACK_TYPE | None = None
        # The number of each subscription, which says if a message is from that one
        self._numbers: dict[str, int] = {}
        self._count = 0

    @callback
    def async_start(self) -> None:
        """Follow the connection of Home Assistant, and say if it is there."""
        self._unfollow = mqtt.async_subscribe_connection_status(self._hass, self._on_status)
        try:
            connected = mqtt.is_connected(self._hass)
        except KeyError:  # the MQTT integration has gone
            connected = False
        if connected:
            self._on_status(True)

    async def async_stop(self, last_word: str | None) -> None:
        """Say the last word on the availability topic, and end the subscriptions."""
        self._stopped = True
        if self._unfollow:
            self._unfollow()
            self._unfollow = None
        self._unsubscribe_all()
        if last_word is not None and self._connected:
            await self._async_publish(self._availability_topic, last_word.encode(), retain=True)
        self._connected = False

    @callback
    def async_publish(self, topic: str, payload: str | bytes, *, retain: bool) -> None:
        """Publish as the bridge does on Wi-Fi, with QoS 0, and after its subscriptions.

        Home Assistant collects subscriptions for a moment before it sends them. The broker has
        to get them first, as it does from a bridge on Wi-Fi. Or somebody sees the bridge online,
        or one of its entities, and presses a button that the bridge never hears of.
        """
        if not self._connected or self._stopped:
            return
        if isinstance(payload, str):
            payload = payload.encode()
        if self._pending or self._held:
            self._held.append((topic, payload, retain))
        else:
            self._publish(topic, payload, retain)

    def _publish(self, topic: str, payload: bytes, retain: bool) -> None:
        # It starts at once, so the messages go out in the order of the bridge
        self._hass.async_create_task(
            self._async_publish(topic, payload, retain=retain), eager_start=True
        )

    async def _async_publish(self, topic: str, payload: bytes, *, retain: bool) -> None:
        try:
            await mqtt.async_publish(self._hass, topic, payload, 0, retain)
        except HomeAssistantError as err:  # the connection went in between
            _LOGGER.debug("Can't publish on %s for the bridge: %s", topic, err)

    @callback
    def async_say(self, availability: str) -> None:
        """Set the availability of the bridge."""
        self.async_publish(self._availability_topic, availability, retain=True)

    @callback
    def async_subscribe(self, topic: str) -> None:
        """Subscribe until the connection ends. The broker then sends what it keeps there."""
        if not self._connected or self._stopped or topic in self._subscriptions:
            return
        self._subscriptions[topic] = None
        self._count += 1
        self._numbers[topic] = self._count
        self._hass.async_create_task(self._async_subscribe(topic, self._count), eager_start=True)

    async def _async_subscribe(self, topic: str, number: int) -> None:
        try:
            unsubscribe = await mqtt.async_subscribe(
                self._hass, topic, partial(self._message, topic, number), qos=0, encoding=None
            )
        except HomeAssistantError as err:
            _LOGGER.debug("Can't subscribe to %s for the bridge: %s", topic, err)
            if self._numbers.get(topic) == number:
                del self._numbers[topic]
                del self._subscriptions[topic]
            return
        if self._numbers.get(topic) != number:
            unsubscribe()  # it ended in between
            return
        self._subscriptions[topic] = unsubscribe
        self._pending[topic] = mqtt.async_on_subscribe_done(
            self._hass, topic, 0, partial(self._subscribed, topic)
        )
        if self._give_up is None:
            self._give_up = self._hass.loop.call_later(SUBSCRIBE_TIMEOUT, self._release, True)

    @callback
    def _subscribed(self, topic: str) -> None:
        if stop_waiting := self._pending.pop(topic, None):
            stop_waiting()
        self._release()

    @callback
    def _release(self, anyway: bool = False) -> None:
        """Publish what waited for the subscriptions."""
        if self._pending and not anyway:
            return
        for stop_waiting in self._pending.values():
            stop_waiting()
        self._pending.clear()
        if self._give_up:
            self._give_up.cancel()
            self._give_up = None
        held, self._held = self._held, []
        for topic, payload, retain in held:
            self._publish(topic, payload, retain)

    @callback
    def async_unsubscribe(self, topic: str) -> None:
        """Unsubscribe."""
        if stop_waiting := self._pending.pop(topic, None):
            stop_waiting()
        self._numbers.pop(topic, None)
        if unsubscribe := self._subscriptions.pop(topic, None):
            unsubscribe()
        self._release()

    def _unsubscribe_all(self) -> None:
        self._held = []
        for topic in list(self._subscriptions):
            self.async_unsubscribe(topic)

    @callback
    def _on_status(self, connected: bool) -> None:
        if self._stopped or connected == self._connected:
            return
        self._connected = connected
        if connected:
            self._on_connected()
        else:
            # The bridge subscribes again when the connection is back, as it does on Wi-Fi
            self._unsubscribe_all()
            self._on_disconnected()

    @callback
    def _message(self, subscription: str, number: int, msg: mqtt.ReceiveMessage) -> None:
        # After a reload, the MQTT integration can still have a subscription that ended here
        if self._stopped or self._numbers.get(subscription) != number:
            return
        # Home Assistant calls each subscription that a message fits, and a broker sends the
        # message once to a connection of the bridge's own. What a broker keeps is different: it
        # sends that for each new subscription, and so does Home Assistant.
        if not msg.retain and subscription != min(
            (other for other in self._subscriptions if _matches(other, msg.topic)),
            default=subscription,
        ):
            return
        # It is text if something else in Home Assistant has subscribed to the topic as text
        payload = msg.payload
        self._on_message(
            msg.topic, payload.encode() if isinstance(payload, str) else bytes(payload)
        )
