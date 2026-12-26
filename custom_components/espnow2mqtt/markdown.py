"""Names from devices and from the network, in texts that Home Assistant shows as Markdown."""

import re


def as_text(name: str) -> str:
    """Return a name so that Markdown shows it as it is, without links or images."""
    return re.sub(r"([!-/:-@\[-`{-~])", r"\\\1", " ".join(name.split()))
