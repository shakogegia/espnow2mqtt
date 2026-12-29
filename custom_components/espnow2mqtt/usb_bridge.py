"""A bridge on a USB cable.

It has no Wi-Fi, so this opens the port and brings its messages to the MQTT broker and back,
through the connection of Home Assistant's MQTT integration. On MQTT it then looks like any other
bridge.
"""

import asyncio
from collections.abc import Callable
from contextlib import suppress
import logging
import os
import re
import secrets
import struct
from typing import Any, override

from homeassistant.core import HomeAssistant, callback
from homeassistant.util.json import json_loads_object

from . import usb_link
from .channels import Load, parse_loads
from .esphome_bridge import HandoverError
from .usb_broker import Broker
from .usb_link import FromBridge, Request, ToBridge, UsbLink

_LOGGER = logging.getLogger(__name__)

BAUD_RATE = 115200
TICK = 0.25  # seconds
ASK_EVERY = 1.0  # seconds
RETRY_AFTER = 2.0  # seconds
LOOK_EVERY = 10.0  # seconds, for the bridge on other ports
CLOSE_TIMEOUT = 2.0  # seconds, for all of it
WRITE_TIMEOUT = 1.0  # seconds, for the last bytes if nothing reads them
ANSWER_TIMEOUT = 30.0  # seconds. The LED blinks before the bridge answers.
ANNOUNCE_AFTER = 1.0  # seconds, for a bridge that says nothing after its subscriptions
# A board that has just got power needs a few seconds before it answers
NO_ANSWER_AFTER = 10.0

# Reasons why a bridge isn't there, which are also keys of the translations
CONNECTING = "connecting"
CONNECTED = "connected"
NO_PORT = "no_port"
NO_ANSWER = "no_bridge"
OTHER_VERSION = "other_version"
BROKEN = "broken"
NO_BROKER = "no_broker"

# What a bridge uses on the broker, see docs/protocol.md
TOPICS = ("espnow2mqtt/", "homeassistant/device/espnow2mqtt_", "statestream/")

# All commands of one device. Nothing else may have a wildcard.
COMMANDS = re.compile(r"espnow2mqtt/[0-9a-f]{12}/set/\+")
TAKES_FILTERS = 1  # says that to the bridge

COLORS = re.compile(rb"\x1b\[[0-9;]*m")
SECRETS = re.compile(rb"\x1b\[8m.*?(?:\x1b\[28m|\Z)", re.DOTALL)  # which a terminal doesn't show


def _is_of_a_bridge(topic: str) -> bool:
    """Tell if a bridge uses the topic. The rest of the broker is not for what is on a port."""
    if topic.startswith(TOPICS) and not set(topic) & set("+#\0"):
        return True
    _LOGGER.warning("The bridge must not use the topic %r", topic[:100])
    return False


async def async_open_port(
    hass: HomeAssistant, port: str, protocol: asyncio.Protocol
) -> asyncio.Transport:
    """Open a serial port. Raises OSError.

    Both lines stay on, also after the end. On boards with a serial chip they are wired to the
    reset, and only one of them alone, or the end of both on an ESP32-S2, restarts the board.
    """
    # Home Assistant's usb integration installs it, and an import reads files
    serialx = await hass.async_add_import_executor_job(_serialx)
    try:
        transport, _ = await serialx.create_serial_connection(
            hass.loop,
            lambda: protocol,
            port,
            BAUD_RATE,
            dtr_on_open=serialx.PinState.HIGH,
            rts_on_open=serialx.PinState.HIGH,
            dtr_on_close=serialx.PinState.UNDEFINED,
            rts_on_close=serialx.PinState.UNDEFINED,
            close_timeout=WRITE_TIMEOUT,
        )
    except (serialx.SerialException, ValueError, TimeoutError) as err:
        raise OSError(str(err)) from err
    return transport


def _serialx() -> Any:
    import serialx  # noqa: PLC0415

    return serialx


def _device_number(port: str) -> int | None:
    try:
        return os.stat(port).st_rdev
    except OSError:
        return None  # a container doesn't have all ports that it lists


def _find_port(mac: str, port: str) -> str:
    """Return where a board is now, or the same port again if it isn't on another one.

    A chip with USB built in has its MAC address as the serial number. Nothing tells which board is
    behind a serial chip.
    """
    ports = {
        number: info.device
        for info in _serialx().list_serial_ports()
        if (info.serial_number or "").replace(":", "").lower() == mac
        and (number := _device_number(info.device)) is not None
    }
    if _device_number(port) in ports:
        return port
    return next(iter(ports.values()), port)


class UsbBridge(asyncio.Protocol):
    """Keeps the connection to one bridge until async_stop."""

    def __init__(
        self,
        hass: HomeAssistant,
        port: str,
        changed: Callable[[], None],
        found: Callable[[], None] = lambda: None,
        *,
        mac: str = "",
        moved: Callable[[str], None] = lambda _: None,
        with_broker: bool = True,
    ) -> None:
        """Call "found" when the bridge answers, also after each restart of it.

        With its MAC address, this also looks on other ports, and calls "moved" with the one where
        it answers. Without a broker, this only finds out what is on the port.
        """
        self._hass = hass
        self.port = port
        self._changed = changed
        self._found = found
        self._moved = moved
        self._with_broker = with_broker
        self.state = CONNECTING
        self.detail = ""  # why, in the words of the computer
        self.info: dict[str, Any] = {}
        self.channels: list[Load] = []  # how busy they were when the bridge listened

        self._known_mac = mac
        self._open_port = port  # which is another one while this looks for the bridge
        self._looked_at = 0.0
        self._transport: asyncio.Transport | None = None
        self._link = UsbLink(1)
        self._lost: asyncio.Future[None] | None = None  # until the port has to be opened again
        self._asked_at = 0.0
        self._asks_since = 0.0
        self._answers: dict[int, asyncio.Future[str]] = {}
        self._requests = 0
        self._request_lock = asyncio.Lock()
        self._task: asyncio.Task[None] | None = None

        self._broker: Broker | None = None
        self._count = 0  # of the connections to the broker
        self._ready = False  # the bridge knows about the last one
        self._announced = False  # and is online on it, or will be
        self._late: list[tuple[str, bytes]] = []
        self._is_quiet = False
        self._stopping: set[asyncio.Task[None]] = set()

    @property
    def mac(self) -> str:
        """The MAC address, or nothing as long as the bridge hasn't answered."""
        return self.info.get("mac", "")

    @property
    def is_there(self) -> bool:
        """Return if the bridge answers."""
        return self._link.is_open and bool(self.info)

    @callback
    def async_start(self) -> None:
        """Look for the bridge, now and whenever it is gone."""
        self._task = self._hass.async_create_background_task(
            self._run(), f"espnow2mqtt bridge on {self.port}"
        )

    async def async_stop(self) -> None:
        """Let go of the port, and say that the bridge is offline."""
        if self._task:
            self._task.cancel()
            await asyncio.wait([self._task])
        if self._stopping:
            await asyncio.wait(self._stopping)

    async def async_ask(self, request: Request, values: bytes) -> None:
        """Let the bridge do something for the user. Raises HandoverError."""
        # One at a time, because the bridge blinks for only one LED
        async with self._request_lock:
            if not self.is_there:
                raise HandoverError("no_connection")
            self._requests = (self._requests + 1) % 65536
            number = self._requests
            answer = self._answers[number] = self._hass.loop.create_future()
            self._send(ToBridge.REQUEST, struct.pack("<HB", number, request) + values)
            try:
                async with asyncio.timeout(ANSWER_TIMEOUT):
                    error = await answer
            except TimeoutError as err:
                raise HandoverError("no_answer") from err
            finally:
                self._answers.pop(number, None)
        if error:
            raise HandoverError("refused", error)

    # The port

    async def _run(self) -> None:
        while True:
            self._lost = self._hass.loop.create_future()
            try:
                self._transport = await async_open_port(self._hass, self._open_port, self)
            except OSError as err:
                self._set_state(NO_PORT, str(err))
                await self._async_look_elsewhere()
                await asyncio.sleep(RETRY_AFTER)
                continue
            _LOGGER.debug("Opened %s", self._open_port)
            self._new_link()
            try:
                while not self._lost.done():
                    self._tick(self._hass.loop.time())
                    if self.state == NO_ANSWER and await self._async_look_elsewhere():
                        break
                    await asyncio.wait([self._lost], timeout=TICK)
            finally:
                await self._async_close()
            await asyncio.sleep(RETRY_AFTER)

    async def _async_look_elsewhere(self) -> bool:
        """Choose the port to open next. Returns if it is another one.

        The next time, it is the port of the user again: a board can have two, and answer on one.
        """
        now = self._hass.loop.time()
        if not self._known_mac or now - self._looked_at < LOOK_EVERY:
            return False
        self._looked_at = now
        before = self._open_port
        self._open_port = (
            await self._hass.async_add_executor_job(_find_port, self._known_mac, self.port)
            if before == self.port
            else self.port
        )
        return self._open_port != before

    async def _async_close(self) -> None:
        if self._link.is_open:
            self._write(self._link.goodbye())
        self._bridge_is_gone()
        if self._transport:
            transport, self._transport = self._transport, None
            transport.close()  # after the goodbye is out
            with suppress(TimeoutError):
                async with asyncio.timeout(CLOSE_TIMEOUT):
                    await self._lost

    def _tick(self, now: float) -> None:
        if self._link.is_open:
            if self._link.is_silent(now):
                _LOGGER.warning("The bridge on %s doesn't answer any more", self._open_port)
                self._new_link()
            if self._link.is_open and self._with_broker and not self._broker:
                self._start_broker()
        elif now - self._asked_at >= ASK_EVERY:
            self._asked_at = now
            # The questions would pile up if nothing reads them
            if self._transport and not self._transport.get_write_buffer_size():
                self._write(self._link.question())
            if self.state != OTHER_VERSION and now - self._asks_since >= NO_ANSWER_AFTER:
                self._set_state(NO_ANSWER)
        self._write_frames()

    def _new_link(self) -> None:
        self._bridge_is_gone()
        self._asks_since = self._hass.loop.time()
        self._asked_at = 0.0
        self._link = UsbLink(secrets.randbelow(0xFFFFFFFF) + 1)
        self._set_state(CONNECTING)

    def _write(self, data: bytes) -> None:
        if self._transport and not self._transport.is_closing():
            self._transport.write(data)

    def _write_frames(self) -> None:
        for frame in self._link.frames(self._hass.loop.time()):
            self._write(frame)

    @override
    def data_received(self, data: bytes) -> None:
        now = self._hass.loop.time()
        link = self._link
        for event in link.receive(data, now):
            match event:
                case usb_link.Text(text):
                    self._log(text)
                case usb_link.Opened(version) if version != usb_link.VERSION:
                    self._set_state(OTHER_VERSION)
                case usb_link.Closed():
                    _LOGGER.debug("The bridge on %s starts a new session", self._open_port)
                    self._new_link()
                    self._write(self._link.question())
                    break
                case usb_link.Message(kind, body):
                    self._on_message(kind, body)
        self._write_frames()

    @override
    def connection_lost(self, exc: Exception | None) -> None:
        if exc:
            _LOGGER.debug("Lost %s: %s", self._open_port, exc)
        if self._lost and not self._lost.done():
            self._lost.set_result(None)

    def _log(self, text: bytes) -> None:
        for line in COLORS.sub(b"", SECRETS.sub(b"(hidden)", text)).splitlines():
            if line.strip():
                _LOGGER.debug("%s: %s", self._open_port, line.decode(errors="replace").strip())

    # The bridge

    def _send(self, kind: ToBridge, body: bytes = b"") -> None:
        self._link.send(kind, body)
        self._write_frames()

    def _bridge_is_gone(self) -> None:
        self._stop_broker()
        self.info = {}
        for answer in self._answers.values():
            if not answer.done():
                answer.set_exception(TimeoutError())

    def _on_message(self, kind: int, body: bytes) -> None:
        match kind:
            case FromBridge.INFO:
                self._on_info(body)
            case FromBridge.ANSWER if len(body) >= 2:
                answer = self._answers.get(int.from_bytes(body[:2], "little"))
                if answer and not answer.done():
                    answer.set_result(body[2:].decode(errors="replace"))
            case FromBridge.CHANNELS:
                self.channels = parse_loads(body)
            case FromBridge.QUIET:
                self._is_quiet = True
            case FromBridge.READY:
                self._ready = body[:1] == bytes([self._count]) and self._broker is not None
                if self._ready:
                    # Its subscriptions come next, and then what it has to say
                    self._announced = False
                    self._hass.loop.call_later(ANNOUNCE_AFTER, self._announce, self._broker)
            case FromBridge.PUBLISH if len(body) >= 3:
                size = int.from_bytes(body[1:3], "little")
                topic = body[3 : 3 + size].decode(errors="replace")
                if _is_of_a_bridge(topic):
                    self._publish(topic, body[3 + size :], retain=body[0] != 0)
            case FromBridge.SUBSCRIBE if self._ready:
                topic = body.decode(errors="replace")
                if COMMANDS.fullmatch(topic) or _is_of_a_bridge(topic):
                    self._broker.async_subscribe(topic)
            case FromBridge.UNSUBSCRIBE if self._ready:
                self._broker.async_unsubscribe(body.decode(errors="replace"))

    def _on_info(self, body: bytes) -> None:
        try:
            info = json_loads_object(body)
            topic = info["availability_topic"]
        except ValueError, KeyError:
            _LOGGER.warning("The bridge on %s says something that is no JSON", self._open_port)
            return
        if not _is_of_a_bridge(topic):
            return
        self._known_mac = info.get("mac", "")
        if self._open_port != self.port:
            self.port = self._open_port
            self._moved(self.port)
        is_new = not self.info
        moved = not is_new and self.info["availability_topic"] != topic
        self.info = info
        self._is_quiet = False
        if moved:
            self._stop_broker()
        if not info.get("works"):
            self._stop_broker()
            self._set_state(BROKEN)
        else:
            self._start_broker()
            if is_new:
                self._found()
        self._changed()

    # The broker

    def _start_broker(self) -> None:
        if not self._with_broker or not self.info.get("works") or self._broker:
            return
        self._set_state(NO_BROKER)
        self._late = []
        self._broker = Broker(
            self._hass,
            self.info["availability_topic"],
            on_connected=self._broker_connected,
            on_disconnected=self._broker_disconnected,
            on_message=self._from_broker,
        )
        self._broker.async_start()

    def _stop_broker(self) -> None:
        broker, self._broker = self._broker, None
        self._ready = False
        if broker is None:
            return
        self._send(ToBridge.DISCONNECTED)
        # Another bridge has the topic if this one is quiet
        task = self._hass.async_create_task(
            broker.async_stop(None if self._is_quiet else "offline")
        )
        self._stopping.add(task)
        task.add_done_callback(self._stopping.discard)

    @callback
    def _broker_connected(self) -> None:
        late, self._late = self._late, []
        for topic, payload in late:
            self._broker.async_publish(topic, payload, retain=True)
        self._count = (self._count + 1) % 256
        self._ready = False
        self._send(ToBridge.CONNECTED, bytes([self._count, TAKES_FILTERS]))

    @callback
    def _broker_disconnected(self) -> None:
        self._ready = False
        self._send(ToBridge.DISCONNECTED)
        self._set_state(NO_BROKER)

    @callback
    def _from_broker(self, topic: str, payload: bytes) -> None:
        name = topic.encode()
        if not self._ready:
            return
        if len(name) + len(payload) + 3 > usb_link.MAX_MESSAGE:
            _LOGGER.warning("The message on %s is too long for the bridge", topic)
            return
        self._send(ToBridge.MESSAGE, len(name).to_bytes(2, "little") + name + payload)

    def _announce(self, broker: Broker) -> None:
        """Say that the bridge is online. The broker gets that after the subscriptions."""
        if self._ready and not self._announced and broker is self._broker:
            self._announced = True
            broker.async_say("online")
            self._set_state(CONNECTED)

    def _publish(self, topic: str, payload: bytes, *, retain: bool) -> None:
        if self._ready:
            self._announce(self._broker)
            self._broker.async_publish(topic, payload, retain=retain)
        elif retain:
            # It was on its way when the broker went, and the bridge won't repeat it. Without the
            # message that removes a device, for example, Home Assistant would keep that device.
            self._late.append((topic, payload))

    @callback
    def _set_state(self, state: str, detail: str = "") -> None:
        if (state, detail) != (self.state, self.detail):
            self.state, self.detail = state, detail
            self._changed()


async def async_find_bridge(hass: HomeAssistant, port: str) -> dict[str, Any]:
    """Return what the bridge on a port says about itself. Raises HandoverError."""
    done = asyncio.Event()
    bridge = UsbBridge(hass, port, done.set, with_broker=False)
    bridge.async_start()
    try:
        while not bridge.info:
            if bridge.state != CONNECTING:
                raise HandoverError(bridge.state, bridge.detail)
            await done.wait()
            done.clear()
        return bridge.info
    finally:
        await bridge.async_stop()
