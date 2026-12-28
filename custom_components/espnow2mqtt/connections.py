"""How the user wants a device to reach its bridge: by itself, directly, or through one relay.

A bridge has the list in a retained message, so it also knows it after a restart.
"""

import re

DIRECT = "direct"
AUTOMATIC = "auto"  # only to try it, because a device without a choice isn't in the list

# As the bridge reads it. See docs/protocol.md, "Connections"
CONNECTION = re.compile(rf"([0-9a-f]{{12}})=([0-9a-f]{{12}}|{DIRECT})")


def parse_connections(text: str) -> dict[str, str]:
    """Return DIRECT or the MAC address of a relay for each device that has a choice."""
    return dict(found.groups() for word in text.split() if (found := CONNECTION.fullmatch(word)))


def connections_text(connections: dict[str, str]) -> str:
    """Return the message for the bridge. An empty one deletes it."""
    return " ".join(f"{device}={way}" for device, way in sorted(connections.items()))
