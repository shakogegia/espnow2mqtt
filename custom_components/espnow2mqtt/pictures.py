"""Puts the pieces of a picture together.

The bridge has no room for a whole one, so it passes on each piece that a camera sends. Home
Assistant's MQTT integration then gets the picture in one message.
"""

from dataclasses import dataclass, field
import struct
import zlib

from homeassistant.components import mqtt
from homeassistant.core import CALLBACK_TYPE, HomeAssistant, callback

from .const import DOMAIN

HEADER = struct.Struct("<III")  # the CRC-32 and the size of the whole picture, and the offset
MAX_SIZE = 64 * 1024


@dataclass
class _Picture:
    """What has arrived of a picture."""

    crc: int
    size: int
    data: bytearray = field(default_factory=bytearray)


class Pictures:
    """The pictures that are on their way, one for each camera."""

    def __init__(self, hass: HomeAssistant) -> None:
        """Start with nothing."""
        self._hass = hass
        self._arriving: dict[tuple[str, str], _Picture] = {}

    async def async_subscribe(self) -> CALLBACK_TYPE:
        """Listen to all cameras until the returned function is called."""
        return await mqtt.async_subscribe(
            self._hass, f"{DOMAIN}/+/picture/+", self._on_piece, encoding=None
        )

    async def _on_piece(self, msg: mqtt.ReceiveMessage) -> None:
        _, mac, _, key = msg.topic.split("/")
        if not msg.retain and (picture := self._add((mac, key), bytes(msg.payload))):
            # Not retained, or it would look like a new one after each start of Home Assistant
            await mqtt.async_publish(self._hass, f"{DOMAIN}/{mac}/image/{key}", picture)

    @callback
    def _add(self, camera: tuple[str, str], payload: bytes) -> bytes | None:
        """Add a piece. Return the picture if it was the last one."""
        if len(payload) <= HEADER.size:
            return None
        crc, size, offset = HEADER.unpack_from(payload)
        if offset == 0 and size <= MAX_SIZE:
            self._arriving[camera] = _Picture(crc, size)
        picture = self._arriving.get(camera)
        if picture is None:
            return None
        if (picture.crc, picture.size) != (crc, size) or offset > len(picture.data):
            del self._arriving[camera]  # a piece is missing, and nobody sends it again
            return None
        # A piece can come twice, if the device didn't hear that it had arrived
        picture.data[offset:] = payload[HEADER.size :]
        if len(picture.data) < size:
            return None
        del self._arriving[camera]
        return bytes(picture.data) if zlib.crc32(picture.data) == crc else None
