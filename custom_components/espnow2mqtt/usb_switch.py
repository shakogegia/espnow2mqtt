"""Switches a bridge that is plugged into this computer from Wi-Fi to its USB cable.

The bridge downloads the other firmware by itself. If Home Assistant doesn't reach it over the
cable afterwards, it goes back to Wi-Fi after 5 minutes.
"""

import asyncio
from contextlib import suppress
from typing import override

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant, callback

from .handover import HandoverError, async_call_bridge, bridge_with_action, wifi_bridge
from .usb_bridge import CLOSE_TIMEOUT, async_find_bridge, async_open_port

ACTION = "use_usb_cable"

ASK_EVERY = 1.0  # seconds
ANSWER_TIMEOUT = 5.0  # seconds
SWITCH_TIMEOUT = 240  # seconds, with the download. The bridge waits for longer
RETRY_AFTER = 2.0  # seconds

# Improv for serial ports, which the firmware for Wi-Fi speaks: https://www.improv-wifi.com/serial/
IMPROV = b"IMPROV\x01"
RPC, RPC_RESULT = 3, 4
GET_DEVICE_INFO = 3
NAME = 3  # among the texts of the answer, after the firmware, its version and the chip
PROJECT = b"shakogegia.espnow2mqtt"


def _frame(kind: int, body: bytes) -> bytes:
    frame = IMPROV + bytes([kind, len(body)]) + body
    return frame + bytes([sum(frame) % 256]) + b"\n"


def _device_info(data: bytes) -> list[bytes] | None:
    """Return the texts that a device says about itself, from what came out of its port."""
    start = -1
    while (start := data.find(IMPROV, start + 1)) >= 0:
        frame = data[start:]
        head = len(IMPROV) + 2
        if len(frame) < head or len(frame) <= (end := head + frame[head - 1]):
            return None  # the rest is still on its way
        body = frame[head:end]
        is_answer = frame[head - 2] == RPC_RESULT and body[:1] == bytes([GET_DEVICE_INFO])
        if not is_answer or sum(frame[:end]) % 256 != frame[end]:
            continue
        texts, rest = [], body[2:]
        while rest:
            texts.append(rest[1 : 1 + rest[0]])
            rest = rest[1 + rest[0] :]
        return texts
    return None


class _Listener(asyncio.Protocol):
    def __init__(self) -> None:
        self.data = b""
        self.heard = asyncio.Event()
        self.lost = asyncio.Event()

    @override
    def data_received(self, data: bytes) -> None:
        self.data += data
        self.heard.set()

    @override
    def connection_lost(self, exc: Exception | None) -> None:
        self.heard.set()
        self.lost.set()


async def async_find_wifi_bridge(hass: HomeAssistant, port: str) -> str | None:
    """Return the end of the MAC address of the bridge on this port, if it uses Wi-Fi."""
    listener = _Listener()
    try:
        transport = await async_open_port(hass, port, listener)
    except OSError:
        return None
    try:
        for _ in range(round(ANSWER_TIMEOUT / ASK_EVERY)):
            if transport.is_closing():
                return None
            transport.write(_frame(RPC, bytes([GET_DEVICE_INFO, 0])))
            try:
                async with asyncio.timeout(ASK_EVERY):
                    while (info := _device_info(listener.data)) is None:
                        listener.heard.clear()
                        await listener.heard.wait()
            except TimeoutError:
                continue
            if len(info) <= NAME or info[0] != PROJECT:
                return None
            return info[NAME].decode(errors="replace").rpartition("-")[2]
        return None
    finally:
        transport.close()
        # Or the port would still be locked for whoever opens it next
        with suppress(TimeoutError):
            async with asyncio.timeout(CLOSE_TIMEOUT):
                await listener.lost.wait()


@callback
def bridge_to_switch(hass: HomeAssistant, mac_end: str) -> ConfigEntry:
    """Return ESPHome's entry of a bridge that can switch. Raises HandoverError."""
    if (entry := wifi_bridge(hass, mac_end)) is None:
        raise HandoverError("wifi_bridge")
    if bridge_with_action(hass, (entry.unique_id or "").replace(":", ""), ACTION) is None:
        raise HandoverError("wifi_bridge_old")
    return entry


async def async_switch(hass: HomeAssistant, entry: ConfigEntry, port: str) -> str:
    """Install the firmware for the cable, and return the MAC address. Raises HandoverError."""
    mac = (entry.unique_id or "").replace(":", "")
    await async_call_bridge(hass, entry, ACTION, {})
    try:
        async with asyncio.timeout(SWITCH_TIMEOUT):
            while True:
                try:
                    if (await async_find_bridge(hass, port))["mac"] == mac:
                        return mac
                except HandoverError:
                    pass  # it still downloads, or restarts
                await asyncio.sleep(RETRY_AFTER)
    except TimeoutError as err:
        raise HandoverError("not_switched") from err
