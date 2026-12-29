"""Rebuild frames, pairings and sealed secrets from the docs and compare them with the C++ output.

Reads the lines that build/dump_vectors prints on stdin. Each line is a kind
and its fields. This file shares no code with the library: AES-CCM and X25519
come from the cryptography package, and HMAC from Python's standard library.
"""

import hashlib
import hmac
import struct
import sys

from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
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


def check_frame(f):
    number = {
        name: int(f[name])
        for name in ("type", "epoch", "counter", "peer_epoch", "desc_hash", "ttl")
    }
    header = (
        b"E2"
        + bytes([1, number["type"]])
        + bytes.fromhex(f["origin"])
        + struct.pack(
            "<IIIH", number["epoch"], number["counter"], number["peer_epoch"], number["desc_hash"]
        )
        + bytes([number["ttl"]])
    )
    nonce = bytes([DIRECTION[number["type"]]])
    nonce += struct.pack("<II", number["epoch"], number["counter"]) + bytes(4)
    ccm = AESCCM(bytes.fromhex(f["key"]), tag_length=8)
    sealed = ccm.encrypt(nonce, bytes.fromhex(f["payload"]), header[:24])
    return {"sealed": header + sealed}


def check_pairing(f):
    """Takes the bridge's side, while the C++ code takes the device's."""
    device = X25519PrivateKey.from_private_bytes(bytes.fromhex(f["device_private"]))
    bridge = X25519PrivateKey.from_private_bytes(bytes.fromhex(f["bridge_private"]))
    device_public = device.public_key().public_bytes_raw()
    bridge_public = bridge.public_key().public_bytes_raw()
    shared = bridge.exchange(X25519PublicKey.from_public_bytes(device_public))
    code = bytes.fromhex(f["code"])

    def derive(label):
        message = b"espnow2mqtt pair v1" + label + b"\0" + device_public + bridge_public
        message += bytes.fromhex(f["device"]) + bytes.fromhex(f["bridge"])
        message += bytes([len(code)]) + code
        return hmac.new(shared, message, hashlib.sha256).digest()

    return {
        "response": device_public + bridge_public + derive(b"confirm")[:8],
        "key": derive(b"key")[:16],
    }


P = 2**255 - 19
A = 486662  # of Curve25519


def with_lengths(*strings):
    return b"".join(bytes([len(s)]) + s for s in strings)


def cpace_generator(password, channel, session):
    """The point for a password, from draft-irtf-cfrg-cpace and Elligator 2 in RFC 9380."""
    padding = bytes(128 - 1 - len(with_lengths(b"CPace255", password)))
    text = with_lengths(b"CPace255", password, padding, channel, session)
    r = int.from_bytes(hashlib.sha512(text).digest()[:32], "little") % 2**255
    x = -A * pow(1 + 2 * r * r, -1, P) % P
    is_square = pow(x**3 + A * x**2 + x, (P - 1) // 2, P) == 1
    return (x if is_square else (-x - A) % P).to_bytes(32, "little")


def check_code_pairing(f):
    """Takes the bridge's side, while the C++ code takes the device's."""
    f = {name: bytes.fromhex(value) for name, value in f.items()}
    session = f["session"]
    device, bridge = (
        X25519PrivateKey.from_private_bytes(f[side])
        for side in ("device_private", "bridge_private")
    )
    point = cpace_generator(f["code"], b"espnow2mqtt pair v2" + f["device"], session)
    generator = X25519PublicKey.from_public_bytes(point)
    device_public, bridge_public = device.exchange(generator), bridge.exchange(generator)
    shared = bridge.exchange(X25519PublicKey.from_public_bytes(device_public))

    of_bridge = with_lengths(bridge_public, f["bridge"])
    text = with_lengths(b"CPace255_ISK", session, shared, device_public, b"") + of_bridge
    secret = hashlib.sha512(text).digest()
    confirm_key = hashlib.sha512(b"CPaceMac" + session + secret).digest()
    confirm = hmac.new(confirm_key, of_bridge, hashlib.sha256).digest()[:16]
    return {
        "request": session + device_public,
        "response": device_public + bridge_public + confirm,
        "key": hmac.new(secret, b"espnow2mqtt pair v2key", hashlib.sha256).digest()[:16],
    }


def check_sealed(f):
    """Takes the bridge's side and opens what the C++ code sealed as the sender."""
    f = {name: bytes.fromhex(value) for name, value in f.items()}
    mark = b"e2m-sealed-1:"
    receiver = X25519PrivateKey.from_private_bytes(f["receiver_private"])
    sender, sealed = f["travels"][:32], f["travels"][32:]
    shared = receiver.exchange(X25519PublicKey.from_public_bytes(sender))
    message = mark + receiver.public_key().public_bytes_raw() + sender
    key = hmac.new(shared, message, hashlib.sha256).digest()[:16]
    return {"secret": AESCCM(key, tag_length=8).decrypt(bytes(13), sealed, mark + f["purpose"])}


CHECKS = {
    "frame": check_frame,
    "pairing": check_pairing,
    "code_pairing": check_code_pairing,
    "sealed": check_sealed,
}


def main():
    lines = [line for line in sys.stdin.read().splitlines() if line.strip()]
    failed = 0
    for line in lines:
        kind, *items = line.split()
        fields = dict(item.split("=", 1) for item in items)
        for name, expected in CHECKS[kind](fields).items():
            if expected.hex() == fields[name]:
                print(f"check_vectors: {kind} {name} matches the spec ({len(expected)} bytes)")
                continue
            failed += 1
            print(f"check_vectors: {kind} {name} differs")
            print(f"  spec {expected.hex()}")
            print(f"  c++  {fields[name]}")
    if not lines:
        print("check_vectors: nothing on stdin")
    return 1 if failed or not lines else 0


if __name__ == "__main__":
    sys.exit(main())
