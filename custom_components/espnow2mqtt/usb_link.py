"""The computer's end of the USB cable to a bridge, without the port and a clock.

lib/espnow2mqtt/src/espnow2mqtt/usb_link.h describes the format and is the bridge's end.
"""

from collections.abc import Iterator
from dataclasses import dataclass
from enum import IntEnum
import struct
import zlib

VERSION = 1

CHUNK = 240  # bytes of the stream in one frame
WINDOW = 2048  # bytes that may be on their way
MAX_ENCODED = 254
MAX_MESSAGE = 8192  # the bridge ends the session after a bigger one

# In seconds
RESEND = 0.5
PING = 2.0  # the longest pause between two frames
SILENCE = 10.0  # after it, the other side is gone

POSITIONS = 1 << 32


class FrameType(IntEnum):
    """The first byte of a frame."""

    OPEN = 1
    OPENED = 2
    DATA = 3
    ACK = 4
    CLOSE = 5


class FromBridge(IntEnum):
    """What a message from the bridge is."""

    INFO = 1
    READY = 2
    PUBLISH = 3
    SUBSCRIBE = 4
    UNSUBSCRIBE = 5
    ANSWER = 6
    QUIET = 7
    CHANNELS = 8


class ToBridge(IntEnum):
    """What a message to the bridge is."""

    CONNECTED = 1
    DISCONNECTED = 2
    MESSAGE = 3
    REQUEST = 4


class Request(IntEnum):
    """What the bridge can do for the user."""

    SET_BACKUP_KEY = 1
    SET_NAME = 2
    SET_LED = 3
    SET_CHANNEL = 4
    START_UPDATE = 5
    WRITE_UPDATE = 6
    FINISH_UPDATE = 7
    SET_COLOR_LED = 8
    SET_ANTENNA = 9
    LEAVE_USB = 10
    SCAN_CHANNELS = 11


@dataclass(frozen=True)
class Opened:
    """The bridge answered."""

    version: int


@dataclass(frozen=True)
class Closed:
    """The bridge ended the session, or it has restarted."""


@dataclass(frozen=True)
class Message:
    """A message from the bridge, with a type that a newer bridge may have invented."""

    type: int
    body: bytes


@dataclass(frozen=True)
class Text:
    """What is between the frames, which is the bridge's log."""

    text: bytes


type Event = Opened | Closed | Message | Text


def encode(content: bytes) -> bytes:
    """Return a frame with the zeros around it."""
    plain = content + zlib.crc32(content).to_bytes(4, "little")
    out = bytearray([0])
    for run in plain.split(b"\0"):
        while len(run) >= 254:
            out.append(255)
            out += run[:254]
            run = run[254:]  # noqa: PLW2901
        out.append(len(run) + 1)
        out += run
    out.append(0)
    return bytes(out)


def decode(encoded: bytes) -> bytes | None:
    """Return the content of a frame, from what is between two zeros."""
    out = bytearray()
    at = 0
    while at < len(encoded):
        size = encoded[at]
        if at + size > len(encoded):
            return None
        out += encoded[at + 1 : at + size]
        at += size
        if size < 255 and at < len(encoded):
            out.append(0)
    if len(out) <= 4 or zlib.crc32(out[:-4]).to_bytes(4, "little") != out[-4:]:
        return None
    return bytes(out[:-4])


class _Stream:
    """Both directions of one session. As UsbStream in the library."""

    def __init__(self, session: int, now: float) -> None:
        self.session = session
        self.heard = now
        self._sent_at = now
        self._out = bytearray()  # from _confirmed on
        self._confirmed = 0
        self._on_the_way = 0  # bytes of _out
        self._progress_at = now
        self._wanted = 0
        self._ack_due = False
        self._gap = False  # something is missing, and the sender doesn't know it yet
        self._told_gap = False

    @property
    def waiting(self) -> int:
        return len(self._out)

    def write(self, data: bytes) -> None:
        self._out += data

    def on_data(self, position: int, data: bytes, now: float) -> bytes:
        """Return what is new."""
        self.heard = now
        self._ack_due = True
        known = (self._wanted - position) % POSITIONS
        if known > WINDOW:  # it starts later than _wanted
            self._gap = not self._told_gap
            return b""
        if fresh := data[known:]:
            self._wanted = (self._wanted + len(fresh)) % POSITIONS
            self._gap = self._told_gap = False
        return fresh

    def on_ack(self, position: int, again: bool, now: float) -> None:
        self.heard = now
        confirmed = (position - self._confirmed) % POSITIONS
        if confirmed > min(WINDOW, len(self._out)):
            return  # an old one
        if confirmed:
            del self._out[:confirmed]
            self._confirmed = position
            self._on_the_way = max(0, self._on_the_way - confirmed)
            self._progress_at = now
        if again:
            self._on_the_way = 0

    def next(self, now: float) -> bytes | None:
        """Return the content of the next frame, if there is something to send."""
        if self._on_the_way and now - self._progress_at >= RESEND:
            self._on_the_way = 0
        if self._ack_due or now - self._sent_at >= PING:
            gap, self._gap = self._gap, False
            self._told_gap = self._told_gap or gap
            self._ack_due = False
            self._sent_at = now
            return struct.pack("<BIIB", FrameType.ACK, self.session, self._wanted, gap)
        chunk = self._out[self._on_the_way : min(self._on_the_way + CHUNK, WINDOW)]
        if not chunk:
            return None
        if not self._on_the_way:
            self._progress_at = now
        position = (self._confirmed + self._on_the_way) % POSITIONS
        self._on_the_way += len(chunk)
        self._sent_at = now
        return struct.pack("<BII", FrameType.DATA, self.session, position) + chunk


class UsbLink:
    """Finds the bridge at the other end, and then brings messages in both directions."""

    def __init__(self, session: int) -> None:
        """Start with a number that the bridge hasn't seen, and not 0."""
        self._session = session
        self._stream: _Stream | None = None
        self._encoded = bytearray()
        self._in = bytearray()

    @property
    def is_open(self) -> bool:
        """Return if a bridge has answered."""
        return self._stream is not None

    @property
    def waiting(self) -> int:
        """The bytes that the bridge hasn't confirmed."""
        return self._stream.waiting if self._stream else 0

    def question(self) -> bytes:
        """Return the frame that asks for a session. Repeat it until there is an answer."""
        return encode(struct.pack("<BBI", FrameType.OPEN, VERSION, self._session))

    def goodbye(self) -> bytes:
        """End the session. The bridge then doesn't wait for messages any more."""
        self._stream = None
        return encode(struct.pack("<BI", FrameType.CLOSE, self._session))

    def send(self, kind: ToBridge, body: bytes = b"") -> None:
        """Queue a message."""
        if self._stream:
            self._stream.write(struct.pack("<IB", len(body) + 1, kind) + body)

    def frames(self, now: float) -> Iterator[bytes]:
        """Return what to write now. Ask again after each arrival, and every RESEND."""
        while self._stream and (content := self._stream.next(now)):
            yield encode(content)

    def is_silent(self, now: float) -> bool:
        """Return if the bridge is gone."""
        return self._stream is not None and now - self._stream.heard >= SILENCE

    def receive(self, data: bytes, now: float) -> Iterator[Event]:
        """Return what happened."""
        while data:
            part, zero, data = data.partition(b"\0")
            self._encoded += part
            if not zero and len(self._encoded) <= MAX_ENCODED:
                return
            encoded, self._encoded = bytes(self._encoded), bytearray()
            if zero and (content := decode(encoded)):
                yield from self._on_frame(content, now)
            elif encoded:
                yield Text(encoded)

    def _on_frame(self, content: bytes, now: float) -> Iterator[Event]:
        try:
            if content[0] == FrameType.OPENED:
                version, session = struct.unpack_from("<BI", content, 1)
                if session == self._session and self._stream is None:
                    if version == VERSION:
                        self._stream = _Stream(session, now)
                    yield Opened(version)
                return
            (session,) = struct.unpack_from("<I", content, 1)
            if self._stream is None or session not in (self._session, 0):
                return
            if content[0] == FrameType.CLOSE:
                self._stream = None
                yield Closed()
            elif session == 0:
                return
            elif content[0] == FrameType.ACK:
                self._stream.on_ack(*struct.unpack_from("<I?", content, 5), now)
            elif content[0] == FrameType.DATA:
                (position,) = struct.unpack_from("<I", content, 5)
                self._in += self._stream.on_data(position, content[9:], now)
                yield from self._messages()
        except struct.error:
            return

    def _messages(self) -> Iterator[Event]:
        while len(self._in) > 4:
            size = int.from_bytes(self._in[:4], "little")
            if len(self._in) < 4 + size:
                return
            message = bytes(self._in[4 : 4 + size])
            del self._in[: 4 + size]
            if message:
                yield Message(message[0], message[1:])
