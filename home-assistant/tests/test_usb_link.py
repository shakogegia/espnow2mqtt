"""The format for messages over USB, without a port. The library's tests have the same examples."""

import random
import struct

import pytest

from custom_components.espnow2mqtt.usb_link import (
    MAX_ENCODED,
    RESEND,
    SILENCE,
    WINDOW,
    Closed,
    FrameType,
    Message,
    Opened,
    Text,
    ToBridge,
    UsbLink,
    decode,
    encode,
)

SESSION = 0x01020304


def frame(kind, *fields, data=b""):
    layout = {FrameType.OPENED: "<BBI", FrameType.CLOSE: "<BI", FrameType.ACK: "<BIIB"}
    return encode(struct.pack(layout.get(kind, "<BII"), kind, *fields) + data)


def stream(kind, body):
    return struct.pack("<IB", len(body) + 1, kind) + body


def opened(now=0.0):
    link = UsbLink(SESSION)
    assert list(link.receive(frame(FrameType.OPENED, 1, SESSION), now)) == [Opened(1)]
    return link


def test_the_examples_of_the_library():
    assert UsbLink(SESSION).question() == bytes.fromhex("000b010104030201ac20eb8f00")
    assert encode(bytes.fromhex("03000041")) == bytes.fromhex("000203010641f4012a3200")


@pytest.mark.parametrize("size", [1, 5, 249, 250, 251, 254, 255, 600])
def test_every_size(size):
    for content in (bytes(size), b"\1" * size, random.Random(size).randbytes(size)):
        encoded = encode(content)
        assert encoded[0] == encoded[-1] == 0
        assert 0 not in encoded[1:-1]
        assert decode(encoded[1:-1]) == content


def test_the_log_is_between_the_frames():
    link = opened()
    message = frame(FrameType.DATA, SESSION, 0, data=stream(9, b"hello"))
    data = b"[I] a line\r\n" + message + b"[W] another"
    events = [event for byte in data for event in link.receive(bytes([byte]), 1)]
    assert events == [Text(b"[I] a line\r\n"), Message(9, b"hello")]
    # A long text doesn't wait for a zero that may never come
    (event,) = link.receive(b"x" * MAX_ENCODED, 1)
    assert event == Text(b"[W] another" + b"x" * MAX_ENCODED)


def test_what_is_not_for_this_session():
    link = opened()
    assert not list(link.receive(frame(FrameType.DATA, SESSION + 1, 0, data=stream(9, b"")), 1))
    assert not list(link.receive(frame(FrameType.CLOSE, SESSION + 1), 1))
    assert not list(link.receive(encode(b"\4\1"), 1))
    assert list(link.receive(frame(FrameType.CLOSE, 0), 1)) == [Closed()]  # it has restarted
    assert not link.is_open


def test_another_version_gets_no_session():
    link = UsbLink(SESSION)
    assert list(link.receive(frame(FrameType.OPENED, 2, SESSION), 0)) == [Opened(2)]
    assert not link.is_open
    link.send(ToBridge.CONNECTED)
    assert not list(link.frames(5))


def test_silence():
    link = opened(5)
    assert not link.is_silent(4.9 + SILENCE)
    assert link.is_silent(5 + SILENCE)


def test_a_window_and_a_second_try():
    link = opened()
    link.send(ToBridge.MESSAGE, bytes(3 * WINDOW))
    first = list(link.frames(0))
    assert sum(len(decode(f[1:-1])) - 9 for f in first) == WINDOW
    assert not list(link.frames(RESEND / 2))
    assert list(link.frames(RESEND)) == first
    waiting = link.waiting
    assert not list(link.receive(frame(FrameType.ACK, SESSION, 240, 0), RESEND))
    assert link.waiting == waiting - 240
    # What nobody sent can't be confirmed
    assert not list(link.receive(frame(FrameType.ACK, SESSION, 100000, 0), RESEND))
    assert link.waiting == waiting - 240


@pytest.mark.parametrize("position", [0, 2**32 - 5000])
def test_a_bad_cable_loses_and_repeats_nothing(position):
    """Also not after months, when the positions start again at 0."""
    rng = random.Random(1)
    # The bridge's end speaks the same language, apart from the start
    ends = [opened(), opened()]
    for end in ends:
        end._stream._confirmed = end._stream._wanted = position
    sent = [
        [Message(rng.randrange(1, 9), rng.randbytes(rng.randrange(400))) for _ in range(60)]
        for _ in ends
    ]
    got = [[], []]
    for end, messages in zip(ends, sent, strict=True):
        for message in messages:
            end.send(message.type, message.body)
    now = 0.0
    while any(end.waiting for end in ends):
        now += 0.01
        assert now < 300
        for i, end in enumerate(ends):
            for data in end.frames(now):
                noisy = bytearray(data)
                if rng.random() < 0.1:
                    noisy[rng.randrange(len(noisy))] ^= 1 << rng.randrange(8)
                if rng.random() < 0.05:
                    del noisy[rng.randrange(len(noisy)) :]
                got[1 - i] += [
                    event
                    for event in ends[1 - i].receive(bytes(noisy), now)
                    if isinstance(event, Message)
                ]
    assert got == [sent[1], sent[0]]
    assert all((end._stream._confirmed < 2**31) for end in ends)
