#!/usr/bin/env python3
"""Draws the diagrams of the docs: python3 tools/diagrams.py

They are tall and narrow, so that their text is readable on a phone. They bring
their own background, because GitHub and the site can be light or dark.
"""

from html import escape
from pathlib import Path

OUT = Path(__file__).resolve().parents[1] / "docs" / "diagrams"
WIDTH = 420
BACK, LINE, TEXT, SOFT = "#17404a", "#53808a", "#ffffff", "#bcd3d7"
AIR, MQTT, DARK = "#ff9a78", "#8fe0c8", "#12282f"  # ESP-NOW, MQTT, text on both


def text(x, y, lines, color=TEXT, size=16, weight=500, anchor="middle"):
    return "".join(
        f'<text x="{x}" y="{y + i * 19}" fill="{color}" font-size="{size}" '
        f'font-weight="{weight}" text-anchor="{anchor}">{escape(line)}</text>'
        for i, line in enumerate(lines)
    )


def arrow(x1, y1, x2, y2, color):
    """A straight arrow, horizontal or vertical."""
    dx, dy = (x2 > x1) - (x2 < x1), (y2 > y1) - (y2 < y1)
    bx, by = x2 - 11 * dx, y2 - 11 * dy
    return (
        f'<path d="M{x1} {y1}L{bx} {by}" stroke="{color}" stroke-width="3"/>'
        f'<path d="M{x2} {y2}L{bx - 6 * dy} {by - 6 * dx}L{bx + 6 * dy} {by + 6 * dx}z" fill="{color}"/>'
    )


def box(x, y, w, h, fill, extra=""):
    return f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="10" fill="{fill}" {extra}/>'


def save(name, title, height, body):
    OUT.mkdir(exist_ok=True)
    (OUT / f"{name}.svg").write_text(
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {WIDTH} {height}" width="{WIDTH}" '
        f'height="{height}" role="img" font-family="-apple-system,Segoe UI,Roboto,Helvetica,Arial,sans-serif">'
        f"<title>{escape(title)}</title>"
        f'<rect width="{WIDTH}" height="{height}" rx="18" fill="{BACK}"/>{body}</svg>\n'
    )


def data_flow():
    parts = [
        ("Device", "ESP32, asleep most of the time", "#ffd9c9"),
        ("Bridge", "ESP32, always on", "#ffd9c9"),
        ("Mosquitto", "your MQTT broker", "#d2f1e8"),
        ("Home Assistant", "entities, automations, dashboards", "#d2f1e8"),
    ]
    links = [
        ("ESP-NOW", AIR, ["values,", "events, actions"], ["commands,", "states"]),
        ("MQTT", MQTT, ["values,", "events, actions"], ["commands,", "states"]),
        ("MQTT", MQTT, ["values,", "events, actions"], ["commands, states", "(mqtt_statestream)"]),
    ]
    y, body = 20, ""
    for i, (name, what, fill) in enumerate(parts):
        body += box(60, y, 300, 62, fill)
        body += text(210, y + 27, [name], DARK, 18, 700) + text(210, y + 48, [what], DARK, 15)
        y += 62
        if i < len(links):
            kind, color, down, up = links[i]
            body += arrow(170, y + 6, 170, y + 72, color) + arrow(250, y + 72, 250, y + 6, color)
            body += text(210, y + 45, [kind], color, 14, 700)
            body += text(158, y + 34, down, SOFT, 15, anchor="end") + text(262, y + 34, up, SOFT, 15, anchor="start")
            y += 78
    save("data-flow", "How a device reaches Home Assistant", y + 20, body)


def sequence(name, title, lanes, steps):
    """Steps: (from, to, lines) for a packet, (lane, lines) for something a lane
    does, and "sleep" and "wake" for the last lane."""
    gap = WIDTH / len(lanes)
    xs = [round(gap * (i + 0.5)) for i in range(len(lanes))]
    y, body, asleep, sleeps = 78, "", None, []
    for step in steps:
        if step == "sleep":
            asleep = y
            y += 58
        elif step == "wake":
            sleeps.append((asleep, y))
            y += 14
        elif len(step) == 2:
            lane, lines = step
            width = min(max(len(line) for line in lines) * 8.4 + 24, WIDTH - 24)
            x = min(max(xs[lane] - width / 2, 12), WIDTH - 12 - width)
            height = len(lines) * 19 + 15
            body += box(round(x), y, round(width), height, "#0f2f38", f'stroke="{LINE}"')
            body += text(round(x + width / 2), y + 22, lines)
            y += height + 16
        else:
            a, b, lines = step
            color = AIR if len(lanes) - 1 in (a, b) else MQTT
            y += 19 * len(lines)
            body += text((xs[a] + xs[b]) // 2, y - 19 * (len(lines) - 1) - 4, lines)
            y += 8
            away = 5 if b > a else -5
            body += arrow(xs[a] + away, y, xs[b] - away, y, color)
            y += 24
    if asleep and (not sleeps or sleeps[-1][0] != asleep):
        sleeps.append((asleep, y))
    head = "".join(
        f'<path d="M{x} 50V{y}" stroke="{LINE}" stroke-width="2"/>'
        + box(round(x - min(gap - 10, 136) / 2), 18, round(min(gap - 10, 136)), 36, "#ffd9c9" if i else "#d2f1e8")
        + text(x, 41, [lane], DARK, 15, 700)
        for i, (x, lane) in enumerate(zip(xs, lanes))
    )
    night = "".join(
        box(xs[-1] - 33, a, 66, b - a, "#0f2f38") + text(xs[-1], (a + b) // 2 + 5, ["asleep"], SOFT, 15)
        for a, b in sleeps
    )
    save(name, title, y + 16, head + night + body)


HA, BRIDGE, DEVICE = 0, 1, 2

data_flow()
sequence(
    "pairing",
    "How a device pairs",
    ["Home Assistant", "Bridge", "Device"],
    [
        (HA, ["You turn on Pair new devices"]),
        (HA, BRIDGE, ["allow pairing", "for 2 minutes"]),
        (DEVICE, BRIDGE, ["PairReq:", "its public key"]),
        (BRIDGE, ["Is the signal strong enough?"]),
        (BRIDGE, DEVICE, ["PairResp:", "its public key"]),
        (BRIDGE, ["Both work out the same secret key"]),
        (DEVICE, BRIDGE, ["Describe: its", "list of entities"]),
        (BRIDGE, HA, ["MQTT", "discovery"]),
        (HA, ["The device appears, and pairing turns off"]),
    ],
)
sequence(
    "wake-cycle",
    "What a battery device does when it wakes",
    ["Home Assistant", "Bridge", "Device"],
    [
        "sleep",
        "wake",
        (DEVICE, ["Timer or pin wakes it"]),
        (DEVICE, BRIDGE, ["Report:", "new values"]),
        (BRIDGE, DEVICE, ["Ack"]),
        (BRIDGE, HA, ["values"]),
        (DEVICE, ["No answer? It sends again, then", "looks for the bridge on other channels"]),
        "sleep",
    ],
)
sequence(
    "commands",
    "How a command reaches a sleeping device",
    ["Home Assistant", "Bridge", "Device"],
    [
        "sleep",
        (HA, BRIDGE, ["switch on"]),
        (BRIDGE, ["Kept in a queue"]),
        "wake",
        (DEVICE, BRIDGE, ["Report"]),
        (BRIDGE, DEVICE, ["Ack: a command", "is waiting"]),
        (DEVICE, BRIDGE, ["Hello"]),
        (BRIDGE, DEVICE, ["Set: switch on"]),
        (DEVICE, ["It switches on"]),
        (DEVICE, BRIDGE, ["Report: on"]),
        (BRIDGE, HA, ["on"]),
        "sleep",
    ],
)
