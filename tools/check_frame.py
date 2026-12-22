"""Rebuild sealed frames from docs/protocol.md and compare them with the C++ output.

Reads the lines that build/dump_frame prints on stdin. For each line, builds
the frame from the spec with the cryptography package's AESCCM and checks
that it matches the C++ frame byte for byte.
"""

import struct
import sys

from cryptography.hazmat.primitives.ciphers.aead import AESCCM

DEVICE_TO_BRIDGE = 1
BRIDGE_TO_DEVICE = 2
DIRECTION = {
    3: DEVICE_TO_BRIDGE,  # Describe
    4: DEVICE_TO_BRIDGE,  # Report
    5: DEVICE_TO_BRIDGE,  # Hello
    6: DEVICE_TO_BRIDGE,  # Call
    7: BRIDGE_TO_DEVICE,  # State
    8: BRIDGE_TO_DEVICE,  # Set
    9: BRIDGE_TO_DEVICE,  # Ack
}


def build_frame(f):
    header = (
        b"E2"
        + bytes([1, f["type"]])
        + f["origin"]
        + struct.pack("<IIIH", f["epoch"], f["counter"], f["peer_epoch"], f["desc_hash"])
        + bytes([f["ttl"]])
    )
    nonce = bytes([DIRECTION[f["type"]]]) + struct.pack("<II", f["epoch"], f["counter"]) + bytes(4)
    sealed = AESCCM(f["key"], tag_length=8).encrypt(nonce, f["payload"], header[:24])
    return header + sealed


def parse(line):
    fields = dict(item.split("=", 1) for item in line.split())
    out = {name: bytes.fromhex(fields[name]) for name in ("key", "origin", "payload", "frame")}
    for name in ("type", "epoch", "counter", "peer_epoch", "desc_hash", "ttl"):
        out[name] = int(fields[name])
    return out


def main():
    lines = [line for line in sys.stdin.read().splitlines() if line.strip()]
    if not lines:
        print("check_frame: no frames on stdin")
        return 1
    failed = 0
    for line in lines:
        f = parse(line)
        expected = build_frame(f)
        if expected == f["frame"]:
            print(f"check_frame: type {f['type']} frame matches the spec ({len(expected)} bytes)")
        else:
            failed += 1
            print(f"check_frame: type {f['type']} frame differs")
            print(f"  spec {expected.hex()}")
            print(f"  c++  {f['frame'].hex()}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
