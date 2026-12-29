"""Speaks Improv on a serial port, with the firmware of a bridge for Wi-Fi.

https://www.improv-wifi.com/serial/ describes it. What comes out of the port also has the bridge's
log with the Wi-Fi password in it, so none of it goes to the log of Home Assistant.
"""

import asyncio
from collections.abc import AsyncIterator, Callable, Iterator
from contextlib import asynccontextmanager, contextmanager, suppress
import logging
from typing import override

from homeassistant.core import HomeAssistant

from .esphome_bridge import HandoverError
from .usb_bridge import CLOSE_TIMEOUT, async_open_port

ASK_EVERY = 1.0  # seconds
ANSWER_TIMEOUT = 5.0  # seconds
# The bridge gives up after 30 seconds, or 90 if it was in another Wi-Fi
JOIN_TIMEOUT = 100  # seconds

IMPROV = b"IMPROV\x01"
ERROR, RPC, RPC_RESULT = 2, 3, 4  # kinds of frames
WIFI_SETTINGS, GET_DEVICE_INFO = 1, 3  # commands
NAME = 3  # among the texts of the answer, after the firmware, its version and the chip
PROJECT = b"shakogegia.espnow2mqtt"

# They write every byte on a port into the log, if somebody wants to know that much. A port can also
# be on an ESPHome device.
LIBRARIES = ("serialx", "aioesphomeapi")

MAX_NAME, MAX_PASSWORD = 32, 64  # bytes, for any Wi-Fi


def _frame(command: int, *texts: bytes) -> bytes:
    values = b"".join(bytes([len(text)]) + text for text in texts)
    body = bytes([command, len(values)]) + values
    frame = IMPROV + bytes([RPC, len(body)]) + body
    return frame + bytes([sum(frame) % 256]) + b"\n"


def _frames(data: bytes) -> Iterator[tuple[int, bytes]]:
    """Return the kind and the body of each whole frame."""
    start = -1
    head = len(IMPROV) + 2
    while (start := data.find(IMPROV, start + 1)) >= 0:
        frame = data[start:]
        if len(frame) < head or len(frame) <= (end := head + frame[head - 1]):
            continue  # the rest is still on its way
        if sum(frame[:end]) % 256 == frame[end]:
            yield frame[head - 2], frame[head:end]


def _texts(body: bytes) -> list[bytes]:
    """Return what an answer says."""
    texts, rest = [], body[2:]
    while rest:
        texts.append(rest[1 : 1 + rest[0]])
        rest = rest[1 + rest[0] :]
    return texts


class _Nothing(logging.Filter):
    @override
    def filter(self, record: logging.LogRecord) -> bool:
        return False


@contextmanager
def _quiet_libraries() -> Iterator[None]:
    """Keep the bytes on the port out of the log."""
    nothing = _Nothing()
    loggers = [
        logging.getLogger(name)
        for name in (*LIBRARIES, *logging.root.manager.loggerDict)
        if name.partition(".")[0] in LIBRARIES
    ]
    for logger in loggers:
        logger.addFilter(nothing)
    try:
        yield
    finally:
        for logger in loggers:
            logger.removeFilter(nothing)


class ImprovPort(asyncio.Protocol):
    """An open port with maybe a bridge on it."""

    def __init__(self) -> None:
        """Start without the port."""
        self.transport: asyncio.Transport
        self.lost = asyncio.Event()
        self._data = b""
        self._heard = asyncio.Event()

    @override
    def data_received(self, data: bytes) -> None:
        self._data += data
        self._heard.set()

    @override
    def connection_lost(self, exc: Exception | None) -> None:
        self.lost.set()
        self._heard.set()

    async def async_find_bridge(self) -> str | None:
        """Return the end of the MAC address of the bridge on this port, if it uses Wi-Fi."""

        def info(kind: int, body: bytes) -> list[bytes] | None:
            is_answer = kind == RPC_RESULT and body[:1] == bytes([GET_DEVICE_INFO])
            return _texts(body) if is_answer else None

        for _ in range(round(ANSWER_TIMEOUT / ASK_EVERY)):
            if self.lost.is_set():
                return None
            self.transport.write(_frame(GET_DEVICE_INFO))
            with suppress(TimeoutError):
                texts = await self._async_wait(info, ASK_EVERY)
                if len(texts) <= NAME or texts[0] != PROJECT:
                    return None
                return texts[NAME].decode(errors="replace").rpartition("-")[2]
        return None

    async def async_join(self, name: str, password: str) -> None:
        """Let the bridge join a Wi-Fi network, which it then keeps. Raises HandoverError."""

        def result(kind: int, body: bytes) -> bool | None:
            if kind == RPC_RESULT and body[:1] == bytes([WIFI_SETTINGS]):
                return True
            return False if kind == ERROR and any(body) else None

        self._data = b""
        self.transport.write(_frame(WIFI_SETTINGS, name.encode(), password.encode()))
        try:
            joined = await self._async_wait(result, JOIN_TIMEOUT)
        except TimeoutError as err:
            raise HandoverError("no_wifi") from err
        if not joined:
            raise HandoverError("no_wifi")

    async def _async_wait[T](self, find: Callable[[int, bytes], T | None], timeout: float) -> T:
        """Return the first thing that find makes of a frame. Raises TimeoutError."""
        async with asyncio.timeout(timeout):
            while True:
                self._heard.clear()
                for kind, body in _frames(self._data):
                    if (found := find(kind, body)) is not None:
                        return found
                if self.lost.is_set():
                    raise TimeoutError
                await self._heard.wait()


@asynccontextmanager
async def async_improv(hass: HomeAssistant, port: str) -> AsyncIterator[ImprovPort]:
    """Open a port. Raises OSError."""
    improv = ImprovPort()
    improv.transport = await async_open_port(hass, port, improv)
    with _quiet_libraries():
        try:
            yield improv
        finally:
            improv.transport.close()
            # Or the port would still be locked for whoever opens it next
            with suppress(TimeoutError):
                async with asyncio.timeout(CLOSE_TIMEOUT):
                    await improv.lost.wait()


async def async_find_wifi_bridge(hass: HomeAssistant, port: str) -> str | None:
    """Return the end of the MAC address of the bridge on this port, if it uses Wi-Fi."""
    try:
        async with async_improv(hass, port) as improv:
            return await improv.async_find_bridge()
    except OSError:
        return None
