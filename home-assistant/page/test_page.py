"""Uses the ESP-NOW page in a browser, as a user does. Each test leaves the bridge online."""

import base64
import json
from pathlib import Path
import re
import sys
import time

from playwright.sync_api import Page, expect
import pytest

ROOT = Path(__file__).parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from ota import firmware  # noqa: E402


def card(page: Page, title: str):
    return page.locator("section").filter(has=page.get_by_role("heading", name=title, exact=True))


def device_row(page: Page, name: str):
    # Not another device that uses this one as its relay
    return card(page, "Devices").get_by_role("link", name=re.compile(f"^{name}"))


def open_device(page: Page, name: str) -> None:
    device_row(page, name).click()
    expect(page.get_by_role("heading", name=name, level=1)).to_be_visible()


def start_pairing(page: Page):
    page.get_by_role("button", name="Pair new device").click()
    dialog = page.get_by_role("dialog")
    # A board that got its firmware over USB is on already
    expect(dialog).to_contain_text("or press its reset button (RST or EN) if it is already on")
    dialog.get_by_role("button", name="Start pairing").click()
    expect(dialog).to_contain_text("Looking for a device")
    expect(dialog).to_contain_text("or press its reset button (RST or EN) if it is already on")
    return dialog


def test_it_shows_the_bridge_and_its_devices(page, bridge):
    bridge_card = card(page, "ESP-NOW Bridge")
    expect(bridge_card).to_contain_text("Online")
    expect(bridge_card).to_contain_text("Excellent, -57 dBm")
    for name in ("Bedroom climate", "Desk panel", "Garden sensor", "Hall button", "Mailbox"):
        expect(device_row(page, name)).to_be_visible()
    # The broker doesn't keep the packet loss, so Home Assistant may have missed it so far
    bridge("report")
    expect(device_row(page, "Garden sensor")).to_contain_text("12% lost")

    open_device(page, "Desk panel")
    expect(card(page, "Values and controls")).to_contain_text("Brightness")
    expect(page.get_by_text("A1:02:03:04:05:04")).to_be_visible()
    facts = card(page, "ESP32-S3").locator(".facts div")
    expect(facts.filter(has_text="Firmware")).to_contain_text("1.2.0")
    expect(facts.filter(has_text="espnow2mqtt")).to_contain_text(re.compile(r"\d+\.\d+\.\d+$"))
    # All in one row, up to the end of the card
    boxes = [fact.bounding_box() for fact in facts.all()]
    assert len({box["y"] for box in boxes}) == 1
    end = card(page, "ESP32-S3").bounding_box()
    assert boxes[-1]["x"] + boxes[-1]["width"] > end["x"] + end["width"] - 24
    page.get_by_role("button", name="Back").click()
    expect(device_row(page, "Desk panel")).to_be_visible()


def test_it_says_when_a_switch_changes(page, bridge, home):
    bridge("report")
    activity = card(page, "Recent activity").get_by_role("listitem")
    for action, state in (("turn_off", "off"), ("turn_on", "on")):
        home.post(f"/api/services/switch/{action}", json={"entity_id": "switch.desk_panel_led"})
        expect(activity.first).to_contain_text(f"Desk panel: LED, {state}")


def test_a_version_without_anything_for_devices_is_not_offered(page):
    panel = with_data(
        page,
        """(data) => {
            data.bridges[0].health.version = "0.99.0";
            data.device_version = "0.23.0";
            const library = window.library ?? "0.22.0";
            for (const device of data.devices) Object.assign(device, { update: null, library });
            return data;
        }""",
    )
    devices = card(page, "Devices")
    expect(devices).to_contain_text("devices can get espnow2mqtt 0.99.0")
    panel.evaluate("(panel) => { window.library = '0.23.0'; panel.again(); }")
    expect(devices).not_to_contain_text("can get espnow2mqtt")


def test_it_says_how_a_device_gets_a_newer_version(page):
    # The other devices have the newest one
    expect(card(page, "Devices")).not_to_contain_text("can get espnow2mqtt")
    with_data(
        page,
        """(data) => {
            // One build of 0.99.0 is on a bridge already, and a bridge from YAML has ESPHome's version
            data.device_version = data.bridges[0].health.version = "0.99.0";
            const old = { update: null, library: "0.12.0", sw_version: "1.0.0" };
            Object.assign(data.devices.find((d) => d.name === "Garden sensor"), old);
            return data;
        }""",
    )
    # Once for all devices
    devices = card(page, "Devices")
    expect(devices).to_contain_text("5 devices can get espnow2mqtt 0.99.0. They work without it.")
    expect(device_row(page, "Garden sensor")).not_to_contain_text("0.99.0")
    device_row(page, "Garden sensor").click()
    expect(page.get_by_text("espnow2mqtt 0.99.0 is out")).to_contain_text(
        "again and install it over USB"
    )

    def text(**device):
        return page.locator("espnow2mqtt-panel").evaluate(
            """(panel, device) => {
                const known = panel._data.devices.find((d) => d.name === "Garden sensor");
                const hint = panel._renderNewerVersion({ ...known, ...device });
                return hint.values?.[2];
            }""",
            device,
        )

    update = {"installed": "build 1", "latest": "build 1", "in_progress": False}
    assert "install it over ESP-NOW" in text(update=update)
    assert "from your browser" in text(sw_version="0.12.0")
    assert "install it over USB" in text(model="ESP8266")
    assert "install it over ESP-NOW" in text(model="ESP8266", update=update)
    for library in ("0.99.0", "1.0.0", "", "dev"):
        assert text(library=library) is None
    assert text(update={**update, "latest": "build 2"}) is None  # that one comes first


def test_it_says_to_update_an_older_bridge_first(page):
    panel = with_data(
        page,
        """(data) => {
            data.device_version = data.version = "0.99.0";
            for (const bridge of data.bridges) bridge.health.version = window.bridge ?? "0.98.0";
            const old = { update: null, library: "0.12.0", sw_version: "1.0.0" };
            Object.assign(data.devices.find((d) => d.name === "Garden sensor"), old);
            return data;
        }""",
    )
    device_row(page, "Garden sensor").click()
    hint = page.get_by_text("espnow2mqtt 0.99.0 is out")
    expect(hint).to_contain_text("This device works without it. Update the bridge first.")
    panel.evaluate("(panel) => { window.bridge = '0.99.0'; panel.again(); }")
    expect(hint).to_contain_text("This device works without it.")
    expect(hint).not_to_contain_text("Update the bridge first")


def test_it_says_why_the_bridge_cannot_use_a_device(page):
    with_data(
        page,
        """(data) => {
            data.devices.find((d) => d.name === "Garden sensor").problem = "it is too large";
            return data;
        }""",
    )
    device_row(page, "Garden sensor").click()
    expect(page.get_by_text("The bridge can't use")).to_have_text(
        "The bridge can't use what this device sends, because it is too large."
    )


def test_it_says_that_a_bridge_sends_with_low_power(page):
    expect(card(page, "ESP-NOW Bridge")).not_to_contain_text("Transmit power")
    with_data(page, "(data) => { data.bridges[0].health.low_power = true; return data; }")
    expect(card(page, "ESP-NOW Bridge")).to_contain_text("Low, so its range is shorter")


def test_long_range_mode_of_a_bridge(page):
    dialog = page.get_by_role("dialog")
    panel = with_data(
        page,
        "(data) => { data.bridges[0].health.long_range = panel.longRange; return data; }",
    )

    def open_settings(long_range=None):
        panel.evaluate(
            "(panel, on) => { panel.longRange = on ?? undefined; panel.again(); }", long_range
        )
        card(page, "ESP-NOW Bridge").get_by_role("button", name="Settings").click()
        return dialog.locator(".setting", has_text="Long Range mode")

    # A bridge with an ESP32-C2 or an old firmware
    expect(open_settings()).to_be_hidden()
    page.keyboard.press("Escape")

    open_settings(False).get_by_role("button", name="Turn on").click()
    expect(dialog).to_contain_text("The bridge restarts")
    dialog.get_by_role("button", name="Turn on").click()
    expect(dialog).to_be_hidden()
    expect(card(page, "ESP-NOW Bridge")).not_to_contain_text("Long Range mode")

    open_settings(True).get_by_role("button", name="Turn off").click()
    dialog.get_by_role("button", name="Turn off").click()
    expect(dialog).to_be_hidden()
    expect(card(page, "ESP-NOW Bridge")).to_contain_text("Long Range mode")
    assert panel.evaluate("(panel) => panel.calls") == [
        ["set_long_range", {"bridge": "bridge", "on": on}] for on in (True, False)
    ]


def test_it_says_that_a_device_uses_long_range_mode(page, bridge):
    bridge("report")  # or Home Assistant may not have the signals yet
    with_data(
        page,
        """(data) => {
            data.devices.find((d) => d.name === "Mailbox").long_range = true;
            return data;
        }""",
    )
    device_row(page, "Mailbox").click()
    expect(page.get_by_text("in Long Range mode")).to_have_text("Bridge, in Long Range mode")


def test_it_shows_no_packet_loss_before_the_bridge_knows_it(page, bridge):
    bridge("report")  # or Home Assistant may not have the signals yet
    with_data(
        page,
        """(data) => {
            for (const d of data.devices) {
                if (d.name === "Mailbox") d.loss = null;
                if (d.name === "Hall button") d.loss = d.rssi = null;
            }
            return data;
        }""",
    )
    rows = card(page, "Devices").get_by_role("listitem")
    expect(rows.filter(has_text="Mailbox")).to_contain_text("Measuring")
    expect(rows.filter(has_text="Hall button")).not_to_contain_text("Measuring")
    page.get_by_role("link", name="Mailbox").first.click()
    expect(page.locator("dl")).to_contain_text("Measuring")


def test_its_advice_against_packet_loss_fits_the_signal(page):
    def advice(**device):
        return page.locator("espnow2mqtt-panel").evaluate(
            """(panel, device) => {
                const known = panel._data.devices.find((d) => d.name === "Hall button");
                return panel._problems({ ...known, loss: 50, lossy: true, ...device })[0].text;
            }""",
            device,
        )

    assert "Move it closer" in advice(rssi=-80)
    assert advice(rssi=-85).startswith("Its signal is weak, and 50% of its packets get lost.")
    assert "Move it closer" in advice(rssi=None)
    assert "Try another channel" in advice(rssi=-50)
    assert "before 0.6.0" in advice(rssi=-50, model="ESP8266", library="")
    assert "Try another channel" in advice(rssi=-50, model="ESP8266", library="0.8.0")
    assert "Move it closer" in advice(rssi=-80, model="ESP8266")
    assert "on the router" in advice(rssi=-50)
    with_data(page, "(data) => { data.bridges[0].can_set_channel = true; return data; }")
    assert "in the settings of the bridge" in advice(rssi=-50)
    either = "Move it closer to Plug, or Plug closer to the bridge."
    assert either in advice(route="Plug", rssi=-50, relay_rssi=None)
    assert "Move it closer to Plug." in advice(route="Plug", rssi=-50, relay_rssi=-80)
    assert "Move Plug closer to the bridge." in advice(route="Plug", rssi=-80, relay_rssi=-50)


def test_only_a_lasting_loss_needs_attention(page):
    with_data(
        page,
        """(data) => {
            for (const d of data.devices) {
                if (d.name === "Hall button") Object.assign(d, { rssi: -88, loss: 45, lossy: true });
                if (d.name === "Mailbox") Object.assign(d, { rssi: -88, loss: 45, lossy: false });
            }
            return data;
        }""",
    )
    problems = card(page, "Needs attention").get_by_role("listitem")
    expect(problems.filter(has_text="Hall button")).to_contain_text(
        "Move it closer to the bridge, or put a relay in between."
    )
    expect(device_row(page, "Mailbox")).to_contain_text("45%")
    expect(problems.filter(has_text="Mailbox")).to_be_hidden()


def test_a_silent_relay_is_listed_without_the_devices_behind_it(page):
    with_data(
        page,
        """(data) => {
            for (const d of data.devices) {
                if (d.name === "Desk panel") d.quiet = true;
                if (d.name === "Garden sensor") {
                    Object.assign(d, { quiet: true, route: "Desk panel", relay: "a10203040504" });
                }
                if (d.name === "Mailbox") Object.assign(d, { quiet: true, low_battery: true });
            }
            return data;
        }""",
    )
    problems = card(page, "Needs attention").get_by_role("listitem")
    expect(problems.filter(has_text="Desk panel")).to_contain_text("Check its power.")
    expect(problems.filter(has_text="Mailbox")).to_contain_text("so it is probably empty")
    expect(problems.filter(has_text="Garden sensor")).to_be_hidden()
    device_row(page, "Garden sensor").click()
    expect(page.get_by_role("alert")).to_contain_text("It connects through Desk panel")


def test_an_open_tab_survives_an_update_of_the_integration(page):
    # It keeps the old page, and gets messages of the new version
    text = page.locator("espnow2mqtt-panel").evaluate(
        """async (panel) => {
            const entry = { time: new Date().toISOString(), mac: null, name: null, bridge: "bridge" };
            const activity = [{ ...entry, type: "online" }, { ...entry, type: "from_the_future" }];
            panel._data = { ...panel._data, activity };
            await panel.updateComplete;
            return panel.renderRoot.querySelector(".activity").innerText;
        }"""
    )
    assert "Bridge connected" in text


def test_a_tag_scanner_leads_to_the_tags(page):
    open_device(page, "Desk panel")
    with_data(
        page,
        """(data) => {
            const scanner = { key: "reader", name: "Reader", platform: "tag", commands: [], event_types: [] };
            for (const d of data.devices) d.entities.push(scanner);
            const read = { time: new Date().toISOString(), type: "tag", detail: "Reader" };
            data.activity = [{ ...read, mac: "a10203040504" }];
            return data;
        }""",
    )
    expect(card(page, "Recent activity")).to_contain_text("Desk panel: Reader read a tag")
    card(page, "Values and controls").get_by_role("button", name="Reader").click()
    page.wait_for_url("**/config/tags")


def test_a_button_says_that_nobody_pressed_it_yet(page):
    open_device(page, "Desk panel")
    page.locator("espnow2mqtt-panel").evaluate(
        """(panel) => {
            const event = (key, name, device_class) => {
                const entity_id = `event.${key}`;
                panel.hass.states[entity_id] = { entity_id, state: "unknown", attributes: { device_class } };
                return { key, name, entity_id, platform: "event", commands: [], event_types: ["press"] };
            };
            const events = [event("bell", "Bell", "doorbell"), event("remote", "Remote")];
            const devices = panel._data.devices.map((d) => ({ ...d, entities: [...d.entities, ...events] }));
            panel._data = { ...panel._data, devices };
        }"""
    )
    values = card(page, "Values and controls")
    expect(values.get_by_role("button", name="Bell")).to_contain_text("Not pressed yet")
    expect(values.get_by_role("button", name="Remote")).to_contain_text("Nothing yet")


def test_a_password_is_not_on_the_screen(page):
    open_device(page, "Desk panel")
    page.locator("espnow2mqtt-panel").evaluate(
        """(panel) => {
            const text = (key, name, state) => {
                const entity_id = `text.${key}`;
                panel.hass.states[entity_id] = { entity_id, state, attributes: { mode: "password" } };
                return { key, name, entity_id, platform: "text", commands: [], event_types: [] };
            };
            const texts = [text("code", "Code", "hunter2"), text("pin", "PIN", "unknown")];
            const devices = panel._data.devices.map((d) => ({ ...d, entities: [...d.entities, ...texts] }));
            panel._data = { ...panel._data, devices };
        }"""
    )
    values = card(page, "Values and controls")
    expect(values.get_by_role("button", name="Code")).to_contain_text("••••••••")
    expect(values.get_by_role("button", name="PIN")).to_contain_text("Unknown")
    expect(page.get_by_text("hunter2")).to_have_count(0)


def test_without_devices_it_offers_to_pair_one(page):
    # In one step, because the next message from the bridge brings its devices back
    text = page.locator("espnow2mqtt-panel").evaluate(
        """async (panel) => {
            panel._data = { ...panel._data, devices: [] };
            await panel.updateComplete;
            return panel.renderRoot.querySelector("main").innerText;
        }"""
    )
    assert "No devices yet" in text
    assert text.count("Pair new device") == 1
    assert "Install the test device" in text


def test_it_shows_which_device_uses_a_relay(page, bridge):
    bridge("report")
    expect(device_row(page, "Garden sensor")).to_contain_text("via Desk panel")
    signal = device_row(page, "Garden sensor").locator(".signal")
    expect(signal).to_have_text(re.compile(r"-7\d dBm\s*via Desk panel"))
    devices = card(page, "Devices")
    devices.get_by_role("button", name="Connections").click()
    relay = devices.get_by_role("listitem").filter(has_text="Through Desk panel")
    expect(relay.get_by_role("link")).to_have_count(1)
    expect(relay.get_by_role("listitem")).to_contain_text(re.compile(r"Garden sensor\s*-7\d dBm"))

    relay.get_by_role("link", name="Garden sensor").click()
    facts = page.locator("dl > div")
    expect(facts.filter(has_text="Signal at Desk panel")).to_contain_text("Fair, -7")
    page.get_by_role("button", name="Back").click()
    expect(relay).to_be_visible()
    devices.get_by_role("button", name="List").click()
    expect(device_row(page, "Mailbox")).to_contain_text("3% lost")


def test_the_connections_dont_look_like_a_chain(page):
    # The garden sensor's packet went through the desk panel, whose own went through the mailbox
    with_data(
        page,
        """(data) => {
            const named = (name) => data.devices.find((d) => d.name === name);
            Object.assign(named("Garden sensor"), { route: "Desk panel", relay: named("Desk panel").mac });
            Object.assign(named("Desk panel"), { route: "Mailbox", relay: named("Mailbox").mac });
            return data;
        }""",
    )
    devices = card(page, "Devices")
    devices.get_by_role("button", name="Connections").click()
    for relay, behind in {"Desk panel": "Garden sensor", "Mailbox": "Desk panel"}.items():
        way = devices.get_by_role("listitem").filter(has_text=f"Through {relay}")
        expect(way.get_by_role("link")).to_have_count(1)
        expect(way.get_by_role("link")).to_contain_text(behind)
    expect(devices.get_by_role("link")).to_have_count(5)


def test_it_says_when_there_are_two_relays(page):
    panel = with_data(
        page,
        """(data) => {
            const garden = data.devices.find((d) => d.name === "Garden sensor");
            Object.assign(garden, { route: "Desk panel", relay: "a10203040504", relays: 2 });
            const mailbox = data.devices.find((d) => d.name === "Mailbox");
            garden.first_relay = window.named ? mailbox.mac : null;
            garden.relay_rssi = window.named ? -64 : null;
            return data;
        }""",
    )
    expect(device_row(page, "Garden sensor").locator(".signal")).to_contain_text(
        "via Desk panel (2 relays)"
    )
    devices = card(page, "Devices")
    devices.get_by_role("button", name="Connections").click()
    way = devices.get_by_role("listitem").filter(has_text="Through")
    expect(way).to_contain_text(re.compile(r"Through Desk panel \(2 relays\)\s*Garden sensor"))
    panel.evaluate("(panel) => { window.named = true; panel.again(); }")
    expect(way).to_contain_text(re.compile(r"Through Mailbox, then Desk panel\s*Garden sensor"))
    expect(way.locator(".level")).to_have_text("-64 dBm")
    devices.get_by_role("button", name="List").click()
    row = device_row(page, "Garden sensor").first
    expect(row.locator(".signal")).to_contain_text("via Mailbox, then Desk panel")


def test_it_says_how_long_a_device_is_awake(page):
    panel = with_data(
        page,
        """(data) => {
            Object.assign(data.devices.find((d) => d.name === "Garden sensor"), window.wakes);
            return data;
        }""",
    )
    device_row(page, "Garden sensor").click()
    fact = page.locator(".facts div").filter(has_text="Awake")
    expect(fact).to_have_count(0)  # its firmware is too old to say it
    for wakes, text in (
        ({"awake_ms": 423, "wakes_every": None}, "0.42 s each time"),
        ({"awake_ms": 423, "wakes_every": 597}, "0.42 s every 10 min"),
        ({"awake_ms": 21400, "wakes_every": 45}, "21 s every 45 s"),
    ):
        panel.evaluate("(panel, wakes) => { window.wakes = wakes; panel.again(); }", wakes)
        expect(fact).to_contain_text(text)


def test_it_says_what_a_device_does_between_its_reports(page):
    panel = with_data(
        page,
        """(data) => {
            Object.assign(data.devices.find((d) => d.name === "Garden sensor"), window.facts);
            return data;
        }""",
    )
    device_row(page, "Garden sensor").click()
    status = page.locator(".device .status")
    known = {"awake": False, "awake_ms": 423, "wakes_every": 200, "interval": None, "quiet": False}
    for change, text in (
        # A door can wake it too, so the average of its wakes is not when it reports
        ({}, "Sleeps between reports"),
        ({"interval": 597}, "Sleeps, and reports about every 10 min"),
        # It has not said that it slept
        ({"interval": 603, "awake_ms": None}, None),
        ({"interval": 603, "awake": True, "awake_ms": None}, None),
        # It should have reported by now
        ({"interval": 603, "quiet": True}, None),
    ):
        panel.evaluate(
            "(panel, facts) => { window.facts = facts; panel.again(); }", {**known, **change}
        )
        if text:
            expect(status).to_contain_text(text)
        else:
            expect(status).not_to_contain_text("Sleeps")
        expect(status).to_contain_text("Seen ")


def test_it_estimates_how_long_a_battery_lasts(page):
    panel = with_data(
        page,
        """(data) => {
            const wakes = { awake_ms: 400, wakes_every: 600, battery: window.battery ?? null };
            const garden = data.devices.find((d) => d.name === "Garden sensor");
            Object.assign(garden, wakes, window.now);
            return data;
        }""",
    )
    device_row(page, "Garden sensor").click()
    page.get_by_role("button", name="Estimate").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_label("Capacity").fill("2000")
    # A board fills in its typical current. Another number is an own one
    board = dialog.get_by_label("Board")
    expect(board).to_have_value("")
    board.select_option("T7-S3")
    current = dialog.get_by_label("Current in deep sleep")
    expect(current).to_have_value("35")
    current.fill("20")
    expect(board).to_have_value("")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_have_count(0)
    ((kind, sent),) = panel.evaluate("(panel) => panel.calls")
    assert kind == "set_battery"
    battery = {"capacity": 2000, "sleep_current": 20}
    assert sent == {"mac": "a10203040501", **battery}

    # The battery is at 9%. In 730 hours, it loses 3% by itself
    def shows(battery, left, full, awake, asleep, lost):
        panel.evaluate("(panel, b) => { window.battery = b; panel.again(); }", battery)
        text = card(page, f"Its battery has {left} left")
        expect(text).to_contain_text(
            f"with {battery['capacity']} mAh lasts {full}, and this one is at 9%."
        )
        expect(text).to_contain_text(f"{awake}% goes to the time awake")
        expect(text).to_contain_text(f"{asleep}% to deep sleep")
        expect(text).to_contain_text(f"The other {lost}% is what a battery loses by itself")
        return text

    # The page remembers the board, and a corrected number in its list counts for it
    chosen = {"capacity": 2000, "sleep_current": 5000, "board": "lilygo-t7-s3"}
    text = shows(chosen, "about 30 days", "about 11 months", 42, 17, 41)
    expect(text).to_contain_text("to deep sleep at 35 µA")
    page.get_by_role("button", name="Change").click()
    expect(board).to_have_value("lilygo-t7-s3")
    expect(current).to_have_value("35")
    # Back to an own value, the number is selected, so that typing replaces it
    board.select_option("Enter my own value")
    expect(current).to_be_focused()
    board.select_option("T7-S3")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_have_count(0)
    _, (_, sent) = panel.evaluate("(panel) => panel.calls")
    assert sent == {"mac": "a10203040501", **chosen, "sleep_current": 35}

    # 0.5 s of 600 at 100 mA are 0.083 mA, deep sleep 0.02 mA, and the battery loses 0.082 mA
    text = shows(battery, "about 32 days", "about 12 months", 45, 11, 44)
    slower = "If the device slept twice as long, a full battery would last about 15 months."
    expect(text).to_contain_text(slower)
    text = shows({**battery, "sleep_current": 5000}, "about 28 hours", "about 13 days", 2, 97, 1)
    better = "With a board that needs half as much in deep sleep, a full battery would last"
    expect(text).to_contain_text(f"{better} about 25 days.")
    # In the first days, there is another hint in its place, which goes away by itself
    panel.evaluate("(panel) => { window.now = { learns_wakes: true }; panel.again(); }")
    expect(text).to_contain_text("gets steadier in one or two days")
    expect(text).not_to_contain_text("half as much")
    panel.evaluate("(panel) => { window.now = { learns_wakes: false }; panel.again(); }")
    expect(text).to_contain_text(better)
    # Half of nearly nothing makes no difference
    huge = {"capacity": 1000000, "sleep_current": 1}
    expect(shows(huge, "about 2 months", "about 27 months", 0, 0, 100)).not_to_contain_text("would")

    # Also in the list
    shows(battery, "about 32 days", "about 12 months", 45, 11, 44)
    page.get_by_role("button", name="Back").click()
    level = device_row(page, "Garden sensor").locator(".battery")
    expect(level).to_have_text(re.compile(r"9%\s*32 days left\s*$"))
    # Nobody has said which battery the others have
    expect(device_row(page, "Bedroom climate").locator(".battery")).to_have_text(
        re.compile(r"78%\s*$")
    )

    # As long as it isn't clear how often it wakes
    panel.evaluate("(panel) => { window.now = { wakes_every: null }; panel.again(); }")
    expect(level).to_have_text(re.compile(r"9%\s*$"))
    device_row(page, "Garden sensor").click()
    unclear = card(page, "How long does its battery last?")
    expect(unclear).to_contain_text("It isn't clear yet how often the device wakes")
    expect(unclear.get_by_role("button", name="Change")).to_be_visible()


def test_a_device_gets_the_connection_that_somebody_chooses(page):
    plug = "a10203040504"
    panel = with_data(
        page,
        """(data) => {
            const named = (name) => data.devices.find((d) => d.name === name);
            // Another test can have used it as one
            for (const d of data.devices) Object.assign(d, { relay: null, first_relay: null });
            named("Desk panel").is_relay = window.relay ?? false;
            Object.assign(named("Garden sensor"), window.choice);
            data.bridges[0].health.connections = window.can;
            return data;
        }""",
    )

    def shows(**known):
        panel.evaluate("(panel, known) => { Object.assign(window, known); panel.again(); }", known)

    dialog = page.get_by_role("dialog")
    settings = page.locator("section.device").get_by_role("button", name="Settings")
    change = dialog.get_by_role("button", name="Change")
    fact = page.locator(".facts div").filter(has=page.get_by_text("Connection", exact=True))
    device_row(page, "Garden sensor").click()
    # Without a relay, there is nothing to choose
    settings.click()
    expect(dialog.get_by_role("button", name="Replace")).to_be_visible()
    expect(change).to_have_count(0)
    expect(fact).to_have_count(0)

    shows(relay=True)
    expect(fact).to_contain_text("Automatic")
    expect(dialog.locator(".setting").first).to_contain_text("Automatic")
    change.click()
    expect(dialog).to_contain_text("needs a newer version")
    expect(dialog.get_by_role("button", name="Save")).to_be_disabled()
    dialog.get_by_role("button", name="Cancel").click()

    shows(can=True)
    settings.click()
    change.click()
    choice = dialog.get_by_label("Connection")
    ways = ["Automatic", "Straight to the bridge", "Through Desk panel"]
    expect(choice.get_by_role("option")).to_have_text(ways)
    expect(choice).to_have_value("")
    choice.select_option("Through Desk panel")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_have_count(0)

    shows(choice={"connection": plug})
    expect(fact).to_contain_text("Through Desk panel")
    warning = page.get_by_text("reach the bridge")
    expect(warning).to_have_count(0)
    shows(choice={"connection": plug, "choice_failed": True})
    expect(warning).to_contain_text("It doesn't reach the bridge through Desk panel, so")
    shows(choice={"connection": "direct", "choice_failed": True})
    expect(warning).to_contain_text("It doesn't reach the bridge without a relay, so")
    settings.click()
    change.click()
    expect(choice).to_have_value("direct")
    choice.select_option("Automatic")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_have_count(0)
    garden = "a10203040501"
    assert panel.evaluate("(panel) => panel.calls") == [
        ["set_connection", {"mac": garden, "connection": plug}],
        ["set_connection", {"mac": garden, "connection": None}],
    ]


def test_it_says_why_the_signal_at_a_relay_is_missing(page):
    reason = "To see how well Desk panel hears {}, update {} to espnow2mqtt 0.14.0 or later."
    change = """(data) => {
        for (const d of data.devices) {
            if (d.name === "Desk panel") Object.assign(d, { library: "0.12.0" }, window.relay);
            if (d.name === "Garden sensor") Object.assign(d, { route: "Desk panel", relay: "a10203040504", relay_rssi: null });
        }
        data.bridges[0].health.version = BRIDGE;
        return data;
    }"""
    panel = with_data(page, change.replace("BRIDGE", "'0.12.0'"))
    row = device_row(page, "Garden sensor")
    expect(row.locator(".signal")).to_have_text("via Desk panel")
    devices = card(page, "Devices")
    devices.get_by_role("button", name="Connections").click()
    both = "ESP-NOW Bridge and Desk panel"
    expect(devices).to_contain_text(reason.format("the devices behind it", both))
    devices.get_by_role("link", name="Garden sensor").click()
    expect(page.get_by_text(reason.format("this device", both))).to_be_visible()
    expect(page.locator("dl")).to_contain_text("Not measured")

    def why(relay, version="0.14.0"):
        return panel.evaluate(
            """(panel, [relay, version]) => {
                const known = panel._data.devices.find((d) => d.name === "Desk panel");
                Object.assign(known, relay);
                panel._data.bridges[0].health.version = version;
                const device = panel._data.devices.find((d) => d.name === "Garden sensor");
                return panel._whyNoSignal(device, "it");
            }""",
            [relay, version],
        )

    assert why({}) == reason.format("it", "Desk panel")
    assert why({"library": "0.14.0"}).startswith("Desk panel hasn't said yet")
    assert why({"model": "ESP8266"}).startswith("Desk panel is an ESP8266")

    # It never can, so nobody has to wait for it
    panel.evaluate("(panel) => { window.relay = { model: 'ESP8266' }; panel.again(); }")
    expect(page.locator("dl")).to_contain_text("Not available")
    expect(page.locator("dl")).not_to_contain_text("Not measured")
    page.get_by_role("button", name="Find a good place").click()
    dialog = page.get_by_role("dialog")
    expect(dialog.locator(".reading")).to_be_visible()
    panel.evaluate(
        """(panel) => {
            const relay = panel._data.devices.find((d) => d.name === "Desk panel").mac;
            const heard = { ...panel._dialog.readings.at(-1), route: "Desk panel", relay, relay_rssi: null };
            panel._receivePlace = () => {};
            panel._dialog = { ...panel._dialog, readings: [heard] };
        }"""
    )
    expect(dialog.locator(".reading")).to_have_text(re.compile(r"^\s*Not available\s*$"))
    page.keyboard.press("Escape")
    expect(dialog).to_have_count(0)
    # Without the word Signal next to it, that would be about the device
    page.get_by_role("button", name="Back").click()
    expect(devices).to_contain_text(
        "Desk panel is an ESP8266, which can't measure how well it hears"
    )
    expect(devices).not_to_contain_text("Not available")
    devices.get_by_role("link", name="Garden sensor").click()
    panel.evaluate("(panel) => { window.relay = {}; panel.again(); }")
    expect(page.locator("dl")).to_contain_text("Not measured")

    # With two relays, the first one hears it
    panel.evaluate(
        """(panel) => {
            const named = (name) => panel._data.devices.find((d) => d.name === name);
            Object.assign(named("Garden sensor"), { relays: 2, first_relay: null });
            named("Mailbox").library = "0.14.0";
        }"""
    )
    assert why({}).startswith("The bridge doesn't know yet which relay is before Desk panel.")
    panel.evaluate(
        """(panel) => {
            const named = (name) => panel._data.devices.find((d) => d.name === name);
            named("Garden sensor").first_relay = named("Mailbox").mac;
        }"""
    )
    assert why({}, "0.28.1") == (
        "To see how well Mailbox hears it, update ESP-NOW Bridge to espnow2mqtt 0.29.0 or later."
    )
    assert why({}, "0.29.0").startswith("Mailbox hasn't said yet")


def test_it_says_what_a_device_is_connected_through(page):
    change = """(data) => {
        const garage = window.garage ? [{ ...data.bridges[0], name: "garage", mac: "3485180d0e0f", title: "Garage" }] : [];
        data.bridges = [data.bridges[0], ...garage];
        Object.assign(data.devices.find((d) => d.name === "Mailbox"), window.way);
        return data;
    }"""
    panel = with_data(page, change)
    open_device(page, "Mailbox")
    facts = page.locator(".facts div")
    way = facts.filter(has_text="Connected through").locator("dd")
    own_bridge = facts.filter(has=page.get_by_text("Bridge", exact=True)).filter(
        has_not_text="through"
    )

    def say(garage, **about):
        panel.evaluate(
            "(panel, [garage, way]) => { Object.assign(window, { garage, way }); panel.again(); }",
            [garage, about],
        )

    direct = {"route": "Bridge", "relay": None}
    relayed = {"route": "Desk panel", "relay": "a10203040504"}
    say(False, **direct)
    expect(way).to_have_text("Bridge")
    say(False, **relayed)
    expect(way).to_have_text("Desk panel")
    say(False, **relayed, relays=2)
    expect(way).to_have_text("Desk panel (2 relays)")
    garden = panel.evaluate(
        "(panel) => panel._data.devices.find((d) => d.name === 'Garden sensor').mac"
    )
    say(False, **relayed, relays=2, first_relay=garden)
    expect(way).to_have_text("Garden sensor, then Desk panel")
    expect(facts.filter(has_text="Signal at Garden sensor")).to_be_visible()
    say(False, **relayed, relays=1, first_relay=None)
    expect(way).to_have_text("Desk panel")
    expect(own_bridge).to_have_count(0)
    say(False, route=None, relay=None)
    expect(way).to_have_text("Unknown")
    # With several bridges, it says which one
    say(True, **direct)
    expect(way).to_have_text("ESP-NOW Bridge")
    expect(own_bridge).to_have_count(0)
    say(True, **relayed)
    expect(way).to_have_text("Desk panel")
    expect(own_bridge.locator("dd")).to_have_text("ESP-NOW Bridge")


def test_it_says_what_needs_attention(page, bridge):
    problems = card(page, "Needs attention").get_by_role("listitem")
    bridge("report")
    expect(problems).to_have_count(1)
    expect(problems).to_contain_text("The battery is at 9%. Replace or charge it soon.")
    bridge("quiet")
    try:
        # Home Assistant looks for quiet devices every 10 seconds
        expect(problems.filter(has_text="Bedroom climate")).to_contain_text(
            "No report for less than a minute.", timeout=20_000
        )
        problems.filter(has_text="Bedroom climate").click()
        expect(page.get_by_role("alert")).to_contain_text("Check its power or battery")
        page.get_by_role("button", name="Back").click()
    finally:
        bridge("talk")
    expect(problems).to_have_count(1)

    bridge("press")
    activity = card(page, "Recent activity")
    expect(activity).to_contain_text("Bedroom climate reports again")
    expect(activity).to_contain_text("Hall button: Button, press")
    activity.get_by_role("button", name="Problems").click()
    expect(activity).to_contain_text("Bedroom climate stopped reporting")
    expect(activity).not_to_contain_text("Hall button: Button, press")


def test_it_says_why_a_device_started(page, bridge):
    bridge("crash")
    activity = card(page, "Recent activity")
    expect(activity).to_contain_text("Desk panel crashed and started again")
    expect(activity).to_contain_text("Its log says where it crashed.")
    # A device that crashes at every start keeps one line
    bridge("crash")
    expect(activity).to_contain_text("2 times since")
    expect(activity.get_by_text("Desk panel crashed and started again")).to_have_count(1)


def test_it_lists_the_warnings_of_the_log_of_a_device(page, bridge):
    bridge("warn")
    activity = card(page, "Recent activity")
    found = activity.get_by_text("Bedroom climate has a warning in its log")
    expect(found).to_be_visible()
    # The line itself is only on the page of the device
    expect(activity).not_to_contain_text("sht4x")
    found.click()
    lines = card(page, "Warnings in its log").get_by_role("listitem")
    expect(lines).to_have_count(1)
    expect(lines).to_contain_text("sht4x: Communication with the sensor failed")
    # The same line again counts on
    bridge("warn")
    expect(lines).to_contain_text("2 times since")
    expect(lines).to_have_count(1)


def test_many_warnings_of_a_device_are_one_line_of_the_activity(page):
    with_data(
        page,
        """(data) => {
            const { mac, name } = data.devices.find((d) => d.name === "Mailbox");
            const line = (minutes, level, message) => ({
                type: "logged", mac, name, level, message, time: new Date(Date.now() - minutes * 6e4).toISOString(),
            });
            data.activity = [line(3, "error", "one"), line(2, "warning", "two"), line(1, "warning", "three")];
            return data;
        }""",
    )
    entries = card(page, "Recent activity").get_by_role("listitem")
    expect(entries).to_have_count(1)
    expect(entries).to_contain_text("Mailbox has 3 warnings in its log")
    entries.get_by_role("link").click()
    lines = card(page, "Warnings in its log").get_by_role("listitem")
    expect(lines).to_have_text([re.compile("three"), re.compile("two"), re.compile("one")])
    expect(card(page, "Recent activity")).to_be_hidden()


def test_it_shows_the_live_log_of_a_device(page, bridge):
    open_device(page, "Desk panel")
    expect(card(page, "Log")).to_be_hidden()  # only a device with the switch has one
    bridge("live")
    log = card(page, "Log")
    expect(log).to_contain_text("without a cable")
    expect(log.get_by_role("listitem")).to_have_count(0)
    log.get_by_role("button", name="Show the log").click()
    expect(log.get_by_role("button", name="Stop")).to_be_visible()
    expect(log).to_contain_text("It stops by itself after 10 minutes")
    lines = log.get_by_role("listitem")
    expect(lines).to_have_count(4)
    expect(lines.first).to_contain_text("app: Running through setup()")
    expect(lines.last).to_contain_text("component: display was marked as failed")
    expect(lines.last).to_have_attribute("data-level", "error")
    # The lines stay to read after it stopped
    log.get_by_role("button", name="Stop").click()
    expect(log.get_by_role("button", name="Show the log")).to_be_visible()
    expect(lines).to_have_count(4)


def test_a_device_that_keeps_crashing_needs_attention(page):
    with_data(
        page,
        """(data) => {
            const { times, minutes, message } = (window.starts ??= { times: 2, minutes: 5, message: "crash" });
            const mac = data.devices.find((d) => d.name === "Desk panel").mac;
            const time = new Date(Date.now() - minutes * 60000).toISOString();
            const since = new Date(Date.now() - 90 * 60000).toISOString();
            data.activity.push({ type: "started", mac, name: "Desk panel", time, since, message, times });
            return data;
        }""",
    )

    def after(times, minutes=5, message="crash"):
        starts = {"times": times, "minutes": minutes, "message": message}
        page.evaluate("(starts) => { window.starts = starts; }", starts)
        page.locator("espnow2mqtt-panel").evaluate("(panel) => panel.again()")
        return card(page, "Needs attention").get_by_role("listitem").filter(has_text="Desk panel")

    expect(card(page, "Recent activity")).to_contain_text("Desk panel crashed and started again")
    expect(after(2)).to_have_count(0)
    problem = after(4)
    expect(problem).to_contain_text(re.compile(r"It crashed 4 times since .*\d.*\. If it happens"))
    expect(problem).to_contain_text("Its log says where it crashed.")
    expect(after(3, message="brownout")).to_contain_text("Its voltage fell too low 3 times since")
    # Not when it is over, or when it was meant
    expect(after(4, minutes=61)).to_have_count(0)
    expect(after(4, message="restart")).to_have_count(0)


def test_it_says_when_home_assistant_finds_no_devices(page, home):
    alert = page.get_by_role("alert").filter(has_text="Devices get no entities")
    expect(alert).to_be_hidden()
    home.set_options("mqtt", {"discovery": False})
    try:
        expect(alert).to_be_visible()
        alert.get_by_role("link", name="the MQTT integration").click()
        expect(page).to_have_url(re.compile("/config/integrations/integration/mqtt$"))
    finally:
        home.set_options("mqtt", {"discovery": True})
    page.goto("/espnow2mqtt")
    expect(device_row(page, "Mailbox")).to_be_visible()
    expect(alert).to_be_hidden()


def test_without_the_broker_it_leads_to_mqtt_and_not_to_a_new_bridge(page):
    with_data(
        page,
        f"""(data) => {{
            const gone = {{ online: false, since: '{LONG_AGO}', offline_since: null }};
            Object.assign(data.bridges[0], gone);
            return Object.assign(data, {{ mqtt_connected: false }});
        }}""",
    )
    bridge_card = card(page, "ESP-NOW Bridge")
    expect(bridge_card).to_contain_text("Waiting for MQTT")
    expect(bridge_card.get_by_role("button", name="Replace")).to_have_count(0)
    expect(bridge_card).not_to_contain_text("Offline")
    open_device(page, "Mailbox")
    alert = page.get_by_role("alert")
    expect(alert).to_have_count(1)
    alert.get_by_role("link", name="the MQTT integration").click()
    expect(page).to_have_url(re.compile("/config/integrations/integration/mqtt$"))


def test_the_keyboard_goes_on_where_it_was(page):
    settings = card(page, "ESP-NOW Bridge").get_by_role("button", name="Settings")
    settings.focus()
    page.keyboard.press("Enter")
    expect(page.get_by_role("dialog")).to_be_visible()
    page.keyboard.press("Escape")
    expect(settings).to_be_focused()
    # A new page starts at its title, and the list at the device that was open
    device_row(page, "Mailbox").focus()
    page.keyboard.press("Enter")
    expect(page.get_by_role("heading", name="Mailbox", level=1)).to_be_focused()
    page.go_back()
    expect(device_row(page, "Mailbox")).to_be_focused()


def test_a_battery_that_only_says_if_it_is_low(page, lamps):
    problems = card(page, "Needs attention").get_by_role("listitem")
    lamps()
    expect(problems.filter(has_text="Lamp 0")).to_contain_text("The battery is low.")
    activity = card(page, "Recent activity")
    expect(activity.get_by_text("Lamp 0 has a low battery", exact=True)).to_be_visible()


def test_a_phone_sorts_the_devices(page, bridge, lamps):
    page.set_viewport_size({"width": 390, "height": 844})
    lamps()
    bridge("report")  # or Home Assistant may not have the signals and the batteries yet
    devices = card(page, "Devices")
    names = devices.locator(".name strong")
    expect(names).to_have_count(9)
    expect(names.first).to_have_text("Bedroom climate")
    devices.get_by_label("Sort devices").select_option("Weak signal")
    expect(names.first).to_have_text("Lamp 3")
    expect(names.last).to_have_text("Desk panel")
    devices.get_by_label("Sort devices").select_option("Low battery")
    expect(names.first).to_have_text("Garden sensor")
    # With few devices, there is nothing to sort
    bridge("fewer")
    expect(devices.get_by_label("Sort devices")).to_be_hidden()


def test_numbers_in_names_are_in_order(page, lamps):
    lamps()
    with_data(
        page,
        """(data) => {
            for (const d of data.devices) d.name = d.name.replace("Lamp 1", "Lamp 10");
            return data;
        }""",
    )
    names = card(page, "Devices").locator(".name strong")
    lamps_shown = names.filter(has_text="Lamp")
    expect(lamps_shown).to_have_text(["Lamp 0", "Lamp 2", "Lamp 3", "Lamp 10"])
    page.get_by_role("button", name="Name").click()
    expect(lamps_shown).to_have_text(["Lamp 10", "Lamp 3", "Lamp 2", "Lamp 0"])


def test_repairs_lead_to_the_device(page, bridge):
    bridge("report")
    page.goto("/config/repairs")
    # Home Assistant looks for problems every 10 seconds
    problem = page.get_by_role("listitem").filter(has_text="Garden sensor has a low battery")
    problem.click(timeout=20_000)
    page.get_by_role("link", name="Learn more").click()
    expect(page.get_by_role("heading", name="Garden sensor", level=1)).to_be_visible()


@pytest.mark.parametrize(
    ("reason", "text"),
    [
        ("TooFarAway", "Hold it within about a meter of the bridge."),
        ("TooManyDevices", "Forget a device that you no longer use."),
        ("NoMemory", "Add another bridge for it."),
        ("AlreadyPaired", "If it lost its key, forget it first."),
        ("BadVersion", "different versions of espnow2mqtt. Update both."),
        ("HasNoCode", "Start again without one."),
        ("TooOldForCode", "update the device first"),
        ("TooManyTries", "Check the code of the device"),
        ("PairingBusy", "The bridge refused the device: PairingBusy."),
    ],
)
def test_it_says_why_a_device_can_not_pair(page, bridge, reason, text):
    dialog = start_pairing(page)
    bridge(f"refuse {reason}")
    expect(dialog.get_by_role("alert")).to_contain_text(text)
    # The bridge still looks for a device
    expect(dialog).to_contain_text("Looking for a device")
    dialog.get_by_role("button", name="Stop").click()
    expect(dialog).to_be_hidden()


def test_it_asks_for_the_code_of_a_device_that_has_one(page, bridge):
    dialog = start_pairing(page)
    bridge("refuse NeedsCode")
    expect(dialog.get_by_role("alert")).to_contain_text("This device has a pairing code.")
    dialog.get_by_label("Pairing code").fill("204816")
    dialog.get_by_role("button", name="Use this code").click()
    # The bridge has the code now, and the device asks again
    expect(dialog.get_by_role("alert")).to_have_count(0)
    expect(dialog).to_contain_text("Looking for a device")
    dialog.get_by_role("button", name="Stop").click()
    expect(dialog).to_be_hidden()


def test_many_devices_can_be_searched(page):
    """The simulated bridge has only a few, so the page gets copies of one."""
    expect(device_row(page, "Mailbox")).to_be_visible()
    page.locator("espnow2mqtt-panel").evaluate(
        """(panel) => {
          panel._receive = () => {};
          const [device] = panel._data.devices;
          const plants = Array.from({ length: 8 }, (_, i) => (
            { ...device, mac: `00000000000${i}`, name: `Plant ${i}`, device_id: null }
          ));
          panel._data = { ...panel._data, devices: [...panel._data.devices, ...plants] };
        }"""
    )
    search = page.get_by_label("Search devices")
    search.fill("plant 3")
    expect(device_row(page, "Plant 3")).to_be_visible()
    expect(device_row(page, "Mailbox")).to_have_count(0)
    search.fill("nothing")
    expect(page.get_by_text("No device matches")).to_be_visible()

    # With fewer devices there is no field to empty, so all of them are back
    page.locator("espnow2mqtt-panel").evaluate(
        "(panel) => (panel._data = { ...panel._data, devices: panel._data.devices.slice(0, 3) })"
    )
    expect(search).to_have_count(0)
    expect(page.get_by_text("No device matches")).to_have_count(0)


def test_a_device_gets_a_name_right_after_pairing(page, bridge):
    dialog = start_pairing(page)
    bridge("pair")
    expect(dialog.get_by_label("Name")).to_have_value("Window contact")
    dialog.get_by_label("Name").fill("Attic window")
    expect(dialog.get_by_label("Area")).to_have_value("")
    dialog.get_by_label("Area").select_option("Bedroom")
    dialog.get_by_role("button", name="Pair another").click()
    expect(dialog.get_by_role("button", name="Start pairing")).to_be_visible()
    dialog.get_by_role("button", name="Cancel").click()
    expect(dialog).to_be_hidden()

    page.get_by_role("link", name="Attic window").first.click()
    expect(page.get_by_role("heading", name="Attic window", level=1)).to_be_visible()
    expect(page.locator(".device .status")).to_contain_text("Bedroom")

    # Home Assistant remembers both for a device that is gone, so give them back first
    page.get_by_role("button", name="Edit").click()
    expect(dialog.get_by_label("Area")).to_have_value("bedroom")
    dialog.get_by_label("Name").fill("")
    dialog.get_by_label("Area").select_option("No area")
    dialog.get_by_role("button", name="Save").click()
    page.get_by_role("button", name="Forget device").click()
    expect(dialog).to_contain_text("Forget Window contact?")
    dialog.get_by_role("button", name="Forget").click()
    expect(dialog).to_be_hidden()
    expect(device_row(page, "Window contact")).to_be_hidden()


def test_a_device_pairs_gets_a_name_and_is_forgotten(page, bridge):
    dialog = start_pairing(page)
    bridge("pair")
    expect(dialog).to_contain_text("Window contact is paired")
    dialog.get_by_role("button", name="Show device").click()
    expect(page.get_by_role("heading", name="Window contact", level=1)).to_be_visible()

    page.get_by_role("button", name="Edit").click()
    dialog.get_by_label("Name").fill("Kitchen window")
    dialog.get_by_role("button", name="Save").click()
    expect(page.get_by_role("heading", name="Kitchen window", level=1)).to_be_visible()

    # An empty name brings back the one of the device
    page.get_by_role("button", name="Edit").click()
    dialog.get_by_label("Name").fill("")
    dialog.get_by_role("button", name="Save").click()
    expect(page.get_by_role("heading", name="Window contact", level=1)).to_be_visible()

    page.get_by_role("button", name="Forget device").click()
    expect(dialog).to_contain_text("Forget Window contact?")
    dialog.get_by_role("button", name="Forget").click()
    expect(dialog).to_be_hidden()
    expect(device_row(page, "Mailbox")).to_be_visible()
    expect(device_row(page, "Window contact")).to_be_hidden()
    expect(card(page, "Recent activity")).to_contain_text("Window contact was forgotten")


# Under a button that somebody has pressed before
LAST_TIME = r"(?:Last time [\w ]+?\s+)?"


def chosen_option(select):
    return select.locator("option:checked")


def test_a_button_controls_a_switch_without_home_assistant(page):
    open_device(page, "Hall button")
    links = card(page, "Direct control")
    expect(links).to_contain_text("Let this device control a light")
    guide = links.get_by_role("link", name="More about it")
    expect(guide).to_have_attribute("href", re.compile("/direct-control$"))
    links.get_by_role("button", name="Add").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_label("When this happens").select_option("Button: hold")
    # The only one that there is
    expect(dialog.get_by_role("checkbox", name="Desk panel: LED")).to_be_checked()
    do = dialog.get_by_role("group", name="Do this")
    expect(do.get_by_role("button", name="Toggle")).to_have_attribute("aria-pressed", "true")
    do.get_by_role("button", name="Turn off").click()
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    row = links.get_by_role("listitem")
    expect(row).to_have_text(re.compile(r"Button\s+hold\s+Turn off\s+Desk panel: LED"))

    # The other device shows it too, and can change it
    page.get_by_role("button", name="Back").click()
    open_device(page, "Desk panel")
    expect(row).to_have_count(1)
    expect(row).to_have_text(re.compile(r"Hall button: Button\s+hold\s+Turn off\s+LED"))
    links.get_by_role("button", name="Change").click()
    when = dialog.get_by_label("When this happens")
    expect(chosen_option(when)).to_have_text("Button: hold")
    group = when.locator("optgroup").filter(has=page.locator("option:checked"))
    expect(group).to_have_attribute("label", "Hall button")
    expect(do.get_by_role("button", name="Turn off")).to_have_attribute("aria-pressed", "true")
    do.get_by_role("button", name="Turn on").click()
    then = dialog.get_by_role("group", name="And then")
    expect(then.get_by_role("button", name="Nothing")).to_have_attribute("aria-pressed", "true")
    then.get_by_role("button", name="Turn off again").click()
    after = dialog.get_by_label("After")
    expect(after).to_have_value("5 min")
    expect(dialog).to_contain_text("What is on already stays on.")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    expect(row).to_have_text(re.compile(r"Turn on\s+LED\s+Off again after 5 min"))

    # Any time up to a day
    links.get_by_role("button", name="Change").click()
    after.select_option("Another time")
    expect(dialog.get_by_label("How long")).to_have_value("5")
    expect(dialog.get_by_label("Unit")).to_have_value("Minutes")
    dialog.get_by_label("How long").fill("25")
    dialog.get_by_label("Unit").select_option("Hours")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_visible()  # that is more than a day
    dialog.get_by_label("How long").fill("90")
    dialog.get_by_label("Unit").select_option("Seconds")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    expect(row).to_have_text(re.compile(r"Off again after 1 min 30 s"))
    links.get_by_role("button", name="Change").click()
    expect(after).to_have_value("Another time")
    expect(dialog.get_by_label("How long")).to_have_value("90")
    expect(dialog.get_by_label("Unit")).to_have_value("Seconds")
    dialog.get_by_role("button", name="Cancel").click()

    links.get_by_role("button", name="Remove").click()
    expect(row).to_have_count(0)
    page.get_by_role("button", name="Undo").click()
    expect(row).to_have_text(re.compile(r"Off again after 1 min 30 s"))
    links.get_by_role("button", name="Remove").click()
    expect(row).to_have_count(0)


def test_a_sensor_controls_a_switch_without_home_assistant(page, bridge):
    bridge("report")  # so that the sensors have a value
    open_device(page, "Desk panel")
    links = card(page, "Direct control")
    expect(links).to_contain_text("Let a button or a sensor control this device")
    links.get_by_role("button", name="Add").click()
    dialog = page.get_by_role("dialog")
    # Home Assistant's own word for an opening
    dialog.get_by_label("When this happens").select_option("Lid: open")
    expect(dialog.get_by_label("LED")).to_be_checked()
    # A sensor can't toggle
    do = dialog.get_by_role("group", name="Do this")
    expect(do.get_by_role("button")).to_have_text(["Turn on", "Turn off"])
    dialog.get_by_role("group", name="And then").get_by_role(
        "button", name="Turn off again"
    ).click()
    expect(dialog.get_by_label("After that ends")).to_have_value("At once")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    row = links.get_by_role("listitem")
    expect(row).to_have_text(
        re.compile(r"Mailbox: Lid\s+open\s+Now closed\s+Turn on\s+LED\s+Off again when that ends")
    )

    links.get_by_role("button", name="Change").click()
    dialog.get_by_label("When this happens").select_option("Temperature goes below")
    expect(dialog).to_contain_text(re.compile(r"Now [\d.]+\s°C"))
    dialog.get_by_label("When this happens").select_option("Soil moisture goes below")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_visible()  # it needs a number
    expect(dialog).to_contain_text("Now 38%")
    dialog.get_by_label("Below (%)").fill("30")
    dialog.get_by_label("Below (%)").press("Tab")
    expect(dialog.get_by_label("Above (%)")).to_have_value("33")
    dialog.get_by_label("Above (%)").fill("35")
    # The fan runs on for a while
    dialog.get_by_label("After that").select_option("10 min")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    expect(row).to_have_text(
        re.compile(
            r"Garden sensor: Soil moisture\s+below 30%\s+Now 38%\s+Turn on\s+LED\s+"
            r"Off again above 35%, 10 min later"
        )
    )
    links.get_by_role("button", name="Remove").click()
    expect(row).to_have_count(0)


def test_a_press_controls_several_lights(page, bridge, lamps):
    lamps()
    open_device(page, "Hall button")
    links = card(page, "Direct control")
    links.get_by_role("button", name="Add").click()
    dialog = page.get_by_role("dialog")
    # Nobody chose one of them yet
    expect(dialog.get_by_role("button", name="Add")).to_be_disabled()
    dimmer = dialog.get_by_role("checkbox", name="Lamp 1: Dimmer")
    do = dialog.get_by_role("group", name="Do this")
    expect(do).to_be_hidden()
    # A light can do nothing that a blind does
    blind = dialog.get_by_role("checkbox", name="Lamp 3: Blind")
    blind.check()
    expect(do.get_by_role("button")).to_have_text(
        ["Open", "Close", "Stop", "One button", "Set position"]
    )
    expect(dimmer).to_be_disabled()
    blind.uncheck()
    dimmer.check()
    expect(blind).to_be_disabled()
    do.get_by_role("button", name="Brighter").click()
    # A switch can't do that, so there is only what both can do
    dialog.get_by_role("checkbox", name="Lamp 2: Power").check()
    expect(do.get_by_role("button")).to_have_text(["Toggle", "Turn on", "Turn off"])
    dialog.get_by_role("checkbox", name="Lamp 2: Power").uncheck()
    do.get_by_role("button", name="Turn on").click()
    dialog.get_by_label("Brightness (%)").fill("20")
    dialog.get_by_role("checkbox", name="Lamp 3: Power").check()
    # A switch has no brightness
    expect(dialog.get_by_label("Brightness (%)")).to_be_hidden()
    expect(do.get_by_role("button", name="Turn on")).to_have_attribute("aria-pressed", "true")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    # Both are in one row, and change together
    rows = links.get_by_role("listitem")
    both = rf"Button\s+press\s+{LAST_TIME}Turn on\s+Lamp 1: Dimmer\s+and\s+Lamp 3: Power"
    expect(rows).to_have_text([re.compile(both)])
    rows.get_by_role("button", name="Change").click()
    expect(dimmer).to_be_checked()
    expect(dialog.get_by_role("checkbox", name="Lamp 3: Power")).to_be_checked()
    expect(dialog.get_by_role("checkbox", name="Lamp 2: Power")).not_to_be_checked()
    dialog.get_by_role("checkbox", name="Lamp 3: Power").uncheck()
    dialog.get_by_label("Brightness (%)").fill("20")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_text([re.compile(r"Turn on\s+Lamp 1: Dimmer\s+at 20%")])

    # The bridge does one thing to a light after the same press
    links.get_by_role("button", name="Add").click()
    dialog.get_by_role("checkbox", name="Lamp 3: Power").check()
    expect(dialog).not_to_contain_text("already does something else")
    dimmer.check()
    expect(dialog).to_contain_text(
        "Lamp 1: Dimmer already does something else when this happens. This takes its place."
    )
    dimmer.uncheck()
    dialog.get_by_label("When this happens").select_option("Button: hold")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_count(2)
    # Also if a change moves one to where the other is
    rows.filter(has_text="hold").get_by_role("button", name="Change").click()
    dimmer.check()
    expect(dialog).not_to_contain_text("already does something else")
    dialog.get_by_label("When this happens").select_option("Button: press")
    expect(dialog).to_contain_text("Lamp 1: Dimmer already does something else")
    dialog.get_by_role("button", name="Cancel").click()

    # The bridge ignores them for a new key, until somebody says that it is the same button
    bridge("renew")
    dimmed = rows.filter(has_text="Dimmer")
    expect(dimmed).to_contain_text("Hall button was paired again. Is it still the same device?")
    expect(dimmed.get_by_role("button", name="Change")).to_be_hidden()
    dimmed.get_by_role("button", name="Use again").click()
    expect(dimmed).not_to_contain_text("paired again")
    expect(rows.filter(has_text="paired again")).to_have_count(1)
    # Nothing brings back one that waits for that answer
    rows.filter(has_text="paired again").get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(1)
    expect(page.get_by_text("Removed from direct control").first).to_be_visible()
    expect(page.get_by_role("button", name="Undo")).to_be_hidden()
    # The bridge would keep it for a lamp that comes back
    rows.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(0)


def test_a_press_sets_a_speed_a_position_and_a_color(page, lamps):
    lamps()
    open_device(page, "Hall button")
    links = card(page, "Direct control")
    dialog = page.get_by_role("dialog")
    do = dialog.get_by_role("group", name="Do this")
    rows = links.get_by_role("listitem")
    add = dialog.get_by_role("button", name="Add")

    # A fan at one of its three speeds
    links.get_by_role("button", name="Add").click()
    dialog.get_by_role("checkbox", name="Lamp 2: Fan").check()
    do.get_by_role("button", name="Turn on").click()
    speed = dialog.get_by_label("Speed (1 to 3)")
    expect(speed).to_have_attribute("placeholder", "As it was")
    speed.fill("4")
    add.click()
    expect(dialog).to_be_visible()  # it has no fourth one
    speed.fill("2")
    # A switch has no speed
    dialog.get_by_role("checkbox", name="Lamp 2: Power").check()
    expect(speed).to_be_hidden()
    dialog.get_by_role("checkbox", name="Lamp 2: Power").uncheck()
    expect(speed).to_have_value("2")
    add.click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_text([re.compile(r"Turn on\s+Lamp 2: Fan\s+at speed 2")])
    rows.get_by_role("button", name="Change").click()
    expect(speed).to_have_value("2")
    dialog.get_by_role("button", name="Cancel").click()
    rows.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(0)

    # A blind that stops halfway
    links.get_by_role("button", name="Add").click()
    dialog.get_by_role("checkbox", name="Lamp 3: Blind").check()
    expect(dialog.get_by_label("Position (%)")).to_be_hidden()
    do.get_by_role("button", name="Set position").click()
    expect(dialog).to_contain_text("0% is closed, and 100% is open.")
    # It stays there, so nothing follows
    expect(dialog.get_by_role("group", name="And then")).to_be_hidden()
    add.click()
    expect(dialog).to_be_visible()  # it needs a number
    dialog.get_by_label("Position (%)").fill("40")
    add.click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_text([re.compile(r"Move\s+Lamp 3: Blind\s+to 40%")])
    rows.get_by_role("button", name="Change").click()
    expect(do.get_by_role("button", name="Set position")).to_have_attribute("aria-pressed", "true")
    expect(dialog.get_by_label("Position (%)")).to_have_value("40")
    dialog.get_by_role("button", name="Cancel").click()
    rows.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(0)

    # A light in a white or in a color
    links.get_by_role("button", name="Add").click()
    dialog.get_by_role("checkbox", name="Lamp 0: Spot").check()
    tint = dialog.get_by_label("Light color")
    expect(tint).to_be_hidden()  # only with "Turn on"
    do.get_by_role("button", name="Turn on").click()
    expect(chosen_option(tint)).to_have_text("As it was")
    tint.select_option("Warm or cold white")
    white = dialog.get_by_label("Color temperature (K)")
    expect(white).to_have_value("2700")
    white.fill("1500")
    add.click()
    expect(dialog).to_be_visible()  # the light has nothing that warm
    white.fill("4000")
    dialog.get_by_label("Brightness (%)").fill("20")
    dialog.get_by_role("group", name="And then").get_by_role(
        "button", name="Turn off again"
    ).click()
    add.click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_text(
        [re.compile(r"Turn on\s+Lamp 0: Spot\s+at 20%, 4000 K\s+Off again after 5 min")]
    )
    rows.get_by_role("button", name="Change").click()
    expect(chosen_option(tint)).to_have_text("Warm or cold white")
    expect(white).to_have_value("4000")
    # The coldest one has to pass the form again, too
    white.fill("6550")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_contain_text("at 20%, 6550 K")
    rows.get_by_role("button", name="Change").click()
    expect(white).to_have_value("6550")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    rows.get_by_role("button", name="Change").click()
    tint.select_option("A color")
    expect(white).to_be_hidden()
    dialog.get_by_label("Pick the color").fill("#ff8000")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_text([re.compile(r"Turn on\s+Lamp 0: Spot\s+at 20%\s+in\s+Off again")])
    expect(rows.get_by_role("img", name="the color #ff8000")).to_be_visible()
    # A light without colors has no such choice
    rows.get_by_role("button", name="Change").click()
    dialog.get_by_role("checkbox", name="Lamp 1: Dimmer").check()
    expect(tint).to_be_hidden()
    expect(dialog.get_by_label("Brightness (%)")).to_have_value("20")
    dialog.get_by_role("button", name="Cancel").click()
    rows.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(0)


def test_a_new_device_changes_nothing_in_an_open_dialog(page, lamps):
    open_device(page, "Hall button")
    card(page, "Direct control").get_by_role("button", name="Add").click()
    dialog = page.get_by_role("dialog")
    light = dialog.get_by_role("checkbox", name="Desk panel: LED")
    expect(light).to_be_checked()  # the only one that there is
    lamps()
    expect(dialog.get_by_role("checkbox", name="Lamp 3: Blind")).to_be_visible()
    expect(light).to_be_checked()
    expect(dialog.get_by_role("button", name="Add")).to_be_enabled()
    dialog.get_by_role("button", name="Cancel").click()


def test_one_button_runs_a_light_for_the_stairs_and_a_blind(page, lamps):
    lamps()
    open_device(page, "Hall button")
    links = card(page, "Direct control")
    dialog = page.get_by_role("dialog")
    do = dialog.get_by_role("group", name="Do this")
    then = dialog.get_by_role("group", name="And then")
    rows = links.get_by_role("listitem")

    # On for a while, and off at once for whoever is through already
    links.get_by_role("button", name="Add").click()
    dialog.get_by_role("checkbox", name="Desk panel: LED").check()
    expect(do.get_by_role("button", name="Toggle")).to_have_attribute("aria-pressed", "true")
    then.get_by_role("button", name="Turn off again").click()
    expect(dialog.get_by_label("After")).to_have_value("5 min")
    expect(dialog).to_contain_text("A press while it is on turns it off at once.")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_text([re.compile(r"Toggle\s+Desk panel: LED\s+Off again after 5 min")])
    rows.get_by_role("button", name="Change").click()
    expect(then.get_by_role("button", name="Turn off again")).to_have_attribute(
        "aria-pressed", "true"
    )
    dialog.get_by_role("button", name="Cancel").click()
    rows.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(0)

    # Open, stop, close and stop
    links.get_by_role("button", name="Add").click()
    dialog.get_by_role("checkbox", name="Lamp 3: Blind").check()
    do.get_by_role("button", name="One button").click()
    expect(dialog).to_contain_text("Each press does the next of open, stop, close and stop.")
    expect(then).to_be_hidden()
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_text(
        [re.compile(r"Open, stop or close\s+Lamp 3: Blind\s+The next one with each press")]
    )
    rows.get_by_role("button", name="Change").click()
    expect(do.get_by_role("button", name="One button")).to_have_attribute("aria-pressed", "true")
    dialog.get_by_role("button", name="Cancel").click()
    rows.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(0)

    # A bridge with older firmware can do neither
    with_data(page, "(data) => { data.bridges[0].health.links_version = 2; return data; }")
    links.get_by_role("button", name="Add").click()
    dialog.get_by_role("checkbox", name="Desk panel: LED").check()
    expect(do.get_by_role("button", name="Toggle")).to_have_attribute("aria-pressed", "true")
    expect(then).to_be_hidden()
    do.get_by_role("button", name="Turn on").click()
    expect(then).to_be_visible()
    dialog.get_by_role("checkbox", name="Desk panel: LED").uncheck()
    dialog.get_by_role("checkbox", name="Lamp 3: Blind").check()
    expect(do.get_by_role("button")).to_have_text(["Open", "Close", "Stop", "Set position"])
    dialog.get_by_role("button", name="Cancel").click()


def test_a_row_can_be_tried_and_says_what_the_bridge_did(page, bridge):
    open_device(page, "Hall button")
    links = card(page, "Direct control")
    dialog = page.get_by_role("dialog")
    rows = links.get_by_role("listitem")

    links.get_by_role("button", name="Add").click()
    dialog.get_by_role("checkbox", name="Desk panel: LED").check()
    dialog.get_by_role("group", name="Do this").get_by_role("button", name="Turn on").click()
    dialog.get_by_role("group", name="And then").get_by_role(
        "button", name="Turn off again"
    ).click()
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_count(1)
    expect(rows).not_to_contain_text("Ran")

    rows.get_by_role("button", name="Try it now").click()
    done = "The bridge did this now, and it ends as it always does."
    expect(page.get_by_text(done).first).to_be_visible()
    expect(rows).to_contain_text("Ran just now")

    # A light that doesn't listen may get nothing
    bridge("answer waits")
    rows.get_by_role("button", name="Try it now").click()
    problem = "Desk panel: LED was not listening, so this may have done nothing"
    expect(page.get_by_text(f"{problem}.", exact=True).first).to_be_visible()
    expect(rows).to_contain_text(f"Just now, {problem}.")
    expect(rows).not_to_contain_text("Ran")
    bridge("answer ran")

    # Nothing to try while it is off, and with a bridge that has older firmware
    rows.get_by_role("switch", name="On").click()
    expect(rows.get_by_role("switch", name="On")).not_to_be_checked()
    expect(rows.get_by_role("button", name="Try it now")).to_be_hidden()
    rows.get_by_role("switch", name="On").click()
    expect(rows.get_by_role("button", name="Try it now")).to_be_visible()
    with_data(page, "(data) => { data.bridges[0].health.links_version = 3; return data; }")
    expect(rows.get_by_role("button", name="Try it now")).to_be_hidden()
    expect(rows.get_by_role("button", name="Change")).to_be_visible()
    page.reload()
    expect(rows).to_have_count(1)
    rows.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(0)


def test_a_row_looks_at_something_first(page, bridge):
    bridge("report")  # so that the sensors have a value
    open_device(page, "Hall button")
    links = card(page, "Direct control")
    dialog = page.get_by_role("dialog")
    rows = links.get_by_role("listitem")
    only_if = dialog.get_by_role("group", name="Only if")
    add = links.get_by_role("button", name="Add")

    add.click()
    dialog.get_by_role("checkbox", name="Desk panel: LED").check()
    dialog.get_by_role("group", name="Do this").get_by_role("button", name="Turn on").click()
    expect(only_if.get_by_role("button", name="Always")).to_have_attribute("aria-pressed", "true")
    only_if.get_by_role("button", name="It is dark").click()
    expect(chosen_option(dialog.get_by_label("Look at"))).to_have_text("Garden sensor: Light level")
    limit = dialog.get_by_label("Below (lx)")
    expect(limit).to_have_value("40")
    expect(dialog).to_contain_text("Now 12 lx, so this would happen.")
    limit.fill("10")
    limit.press("Tab")
    expect(dialog).to_contain_text("Now 12 lx, so nothing would happen.")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    dark = r"Only if Garden sensor: Light level is below 10 lx\. Now 12\slx"
    expect(rows).to_have_text([re.compile(rf"press\s+{LAST_TIME}{dark}\s+Turn on")])

    # The bridge says that it was not dark
    bridge("answer unmet")
    rows.get_by_role("button", name="Try it now").click()
    because = "because Garden sensor: Light level was not below 10 lx"
    expect(page.get_by_text(f"Nothing happened, {because}.").first).to_be_visible()
    expect(rows).to_contain_text(f"Did nothing just now, {because}")
    bridge("answer ran")

    # Another one for the same press, but for another time of the day
    add.click()
    dialog.get_by_role("checkbox", name="Desk panel: LED").check()
    takes_place = "already does something else when this happens"
    expect(dialog).to_contain_text(takes_place)
    only_if.get_by_role("button", name="At certain times").click()
    expect(dialog).not_to_contain_text(takes_place)
    expect(dialog.get_by_label("From")).to_have_value("22:00")
    dialog.get_by_label("From").fill("06:00")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog.get_by_role("alert")).to_have_text("Choose two different times.")
    dialog.get_by_label("Until").fill("22:30")
    expect(dialog).to_contain_text(
        re.compile(r"It is \d+:\d\d\s[AP]M now, so (this|nothing) would happen")
    )
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_count(2)
    timed = rows.filter(has_text=re.compile(r"Only if it is between 6:00\sAM and 10:30\sPM"))
    expect(timed).to_have_count(1)

    timed.get_by_role("button", name="Change").click()
    expect(dialog.get_by_label("Until")).to_have_value("22:30")
    only_if.get_by_role("button", name="Something is on or off").click()
    dialog.get_by_label("Look at").select_option("Mailbox: Lid")
    # Home Assistant's own words for an opening
    dialog.get_by_label("It is").select_option("Closed")
    expect(dialog).to_contain_text("Now closed, so this would happen.")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    lid = rows.filter(has_text="Only if Mailbox: Lid is closed")
    expect(lid).to_have_count(1)

    lid.get_by_role("button", name="Change").click()
    expect(chosen_option(dialog.get_by_label("Look at"))).to_have_text("Mailbox: Lid")
    only_if.get_by_role("button", name="A value is").click()
    dialog.get_by_label("Look at").select_option("Garden sensor: Soil moisture")
    expect(dialog).to_contain_text("Now 38%.")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_visible()  # it needs a number
    dialog.get_by_label("Limit (%)").fill("50")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    moist = rows.filter(has_text="Only if Garden sensor: Soil moisture is above 50%")
    expect(moist).to_have_count(1)

    # What it looks at has it on its page, too
    page.get_by_role("button", name="Back").click()
    open_device(page, "Garden sensor")
    expect(rows).to_have_count(2)
    expect(links).to_contain_text("Only if Light level is below 10 lx")

    # One that always runs takes the place of both
    page.get_by_role("button", name="Back").click()
    open_device(page, "Hall button")
    add.click()
    dialog.get_by_role("checkbox", name="Desk panel: LED").check()
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_count(1)
    expect(links).not_to_contain_text("Only if")
    rows.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(0)

    # A bridge with older firmware can't do it
    with_data(page, "(data) => { data.bridges[0].health.links_version = 4; return data; }")
    add.click()
    dialog.get_by_role("checkbox", name="Desk panel: LED").check()
    expect(dialog.get_by_role("group", name="Do this")).to_be_visible()
    expect(only_if).to_be_hidden()
    dialog.get_by_role("button", name="Cancel").click()


def test_a_row_says_if_it_can_not_look(page):
    panel = with_data(
        page,
        """(data) => {
            const named = (name) => data.devices.find((d) => d.name === name);
            const [source, target] = [named("Hall button").mac, named("Desk panel").mac];
            const garden = named("Garden sensor");
            const link = {
                source, trigger: "button", when: "press", target, control: "led", command: "ON",
                only_if: `${garden.mac} light_level below 40`, works: true, new_key: false,
            };
            data.bridges[0].links = [link];
            const how = window.lookAt;
            if (how === "silent") garden.quiet = true;
            if (how === "gone") {
                link.works = false;
                data.devices = data.devices.filter((d) => d !== garden);
            }
            if (how === "old") data.bridges[0].health.links_version = 4;
            return data;
        }""",
    )
    row = card(page, "Direct control").get_by_role("listitem")
    for state, text in (
        ("silent", "Garden sensor is silent, so this happens in any case until it is back."),
        ("gone", "What this looks at is gone, so it does nothing. Remove it, and add it again."),
        ("old", "The firmware of the bridge is too old for this, so it does nothing."),
    ):
        panel.evaluate("(panel, state) => { window.lookAt = state; panel.again(); }", state)
        expect(row).to_contain_text(text)


def test_the_first_page_lists_all_direct_control(page):
    links = card(page, "Direct control")
    expect(card(page, "Devices")).to_be_visible()
    expect(links).to_be_hidden()  # nobody uses it yet
    open_device(page, "Hall button")
    links.get_by_role("button", name="Add").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    page.get_by_role("button", name="Back").click()
    expect(card(page, "Devices")).to_be_visible()
    rows = links.get_by_role("listitem")
    toggles = rf"Hall button: Button\s+press\s+{LAST_TIME}Toggle\s+Desk panel: LED"
    expect(rows).to_have_text([re.compile(toggles)])

    rows.get_by_role("button", name="Change").click()
    expect(chosen_option(dialog.get_by_label("When this happens"))).to_have_text("Button: press")
    dialog.get_by_role("group", name="Do this").get_by_role("button", name="Turn on").click()
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_text([re.compile(rf"press\s+{LAST_TIME}Turn on\s+Desk panel: LED")])

    # From here, it can be for any two devices
    links.get_by_role("button", name="Add").click()
    dialog.get_by_label("When this happens").select_option("Lid: open")
    expect(dialog.get_by_role("checkbox", name="Desk panel: LED")).to_be_checked()
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_count(2)
    expect(rows.last).to_have_text(re.compile(r"Mailbox: Lid\s+open"))
    rows.first.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(1)
    rows.get_by_role("button", name="Remove").click()
    expect(links).to_be_hidden()


def test_the_dialog_hears_the_button_that_you_press(page, bridge):
    bridge("report")
    open_device(page, "Desk panel")
    card(page, "Direct control").get_by_role("button", name="Add").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_label("When this happens").select_option("Button: press")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    page.get_by_role("button", name="Back").click()

    # On the first page, nobody has chosen a device yet, so it listens at once
    links = card(page, "Direct control")
    links.get_by_role("button", name="Add").click()
    listens = dialog.get_by_role("group", name="Press the button now")
    heard = listens.get_by_role("listitem")
    chosen = dialog.get_by_label("When this happens")
    find = dialog.get_by_role("button", name="Find it by pressing the button")
    expect(listens).to_contain_text("A sensor on a battery reports only now and then")
    expect(find).to_be_hidden()
    expect(heard).to_have_count(0)
    expect(chosen_option(chosen)).to_have_text("Choose, or press the button")
    expect(dialog.get_by_role("spinbutton")).to_have_count(0)
    expect(dialog.get_by_role("button", name="Add")).to_be_disabled()
    bridge("press")
    when = r"\s+(Just now|\d+ seconds ago)\s+Use"
    press = re.compile(rf"Hall button: Button\s+press{when}")
    expect(heard).to_have_text([press])
    expect(listens).not_to_contain_text("A sensor on a battery")
    bridge("press hold")
    hold = re.compile(rf"Hall button: Button\s+hold{when}")
    expect(heard).to_have_text([hold, press])
    bridge("press")  # one more doesn't make the list longer
    expect(heard).to_have_text([press, hold])
    # A sensor that measures comes after what somebody did
    bridge("change moisture 41")
    moist = re.compile(rf"Garden sensor: Soil moisture\s+41%{when}")
    expect(heard).to_have_text([press, hold, moist])
    bridge("change lid ON")
    lid = re.compile(rf"Mailbox: Lid\s+open{when}")
    expect(heard).to_have_text([lid, press, hold, moist])
    expect(heard.nth(1)).to_contain_text(re.compile(r"\d+ seconds ago"))

    dialog.get_by_role("button", name="Use Hall button: Button hold").click()
    expect(chosen_option(chosen)).to_have_text("Button: hold")
    expect(dialog.get_by_role("button", name="Add")).to_be_enabled()
    expect(chosen).to_be_focused()
    expect(listens).to_be_hidden()

    # A value needs a limit, which stays if it is the same sensor again
    find.click()
    expect(listens).to_be_focused()
    expect(heard).to_have_count(0)
    bridge("change moisture 38")
    use = dialog.get_by_role("button", name=re.compile("Use Garden sensor: Soil moisture 38"))
    use.click()
    expect(chosen_option(chosen)).to_have_text("Soil moisture goes above")
    chosen.select_option("Soil moisture goes below")
    dialog.get_by_label("Below (%)").fill("30")
    dialog.get_by_label("Below (%)").press("Tab")
    find.click()
    bridge("change moisture 39")
    dialog.get_by_role("button", name=re.compile("Use Garden sensor: Soil moisture 39")).click()
    expect(chosen_option(chosen)).to_have_text("Soil moisture goes below")
    expect(dialog.get_by_label("Below (%)")).to_have_value("30")

    # Who takes it from the list needs no button any more
    find.click()
    chosen.select_option("Lid: open")
    expect(listens).to_be_hidden()
    dialog.get_by_role("button", name="Cancel").click()

    # A change of a row starts with what it has
    row = links.get_by_role("listitem")
    row.get_by_role("button", name="Change").click()
    expect(find).to_be_visible()
    expect(listens).to_be_hidden()
    dialog.get_by_role("button", name="Cancel").click()
    row.get_by_role("button", name="Remove").click()
    bridge("change moisture 38")
    bridge("change lid OFF")


def test_a_button_that_is_back_was_not_pressed(page):
    said = """(panel, [before, state, changed]) => panel._whatHappened(
        { trigger: "event" },
        { state: before },
        { state, last_changed: changed, attributes: { event_type: "press" } },
    ) ?? null"""
    panel = page.locator("espnow2mqtt-panel")
    then, now = "2026-12-27T08:00:00.000+00:00", "2026-12-28T10:00:00.100+00:00"
    assert panel.evaluate(said, ["unavailable", then, now]) is None
    assert panel.evaluate(said, ["unavailable", "2026-12-28T10:00:00.000+00:00", now]) == "press"
    assert panel.evaluate(said, ["unknown", "2026-12-28T10:00:00.000+00:00", now]) == "press"
    assert panel.evaluate(said, [then, "unavailable", now]) is None
    assert panel.evaluate(said, [then, then, now]) is None


def test_a_light_blinks_so_that_you_find_it(page, bridge, lamps):
    lamps()
    open_device(page, "Hall button")
    card(page, "Direct control").get_by_role("button", name="Add").click()
    dialog = page.get_by_role("dialog")
    controls = dialog.get_by_role("group", name="Control this")
    expect(dialog).to_contain_text("Blink turns it off and on once, so you see which one it is.")
    # Not what sleeps, and nothing that moves
    blinks = controls.get_by_role("button")
    names = ["Desk panel: LED", "Lamp 1: Dimmer", "Lamp 1: Power", "Lamp 2: Power", "Lamp 3: Power"]
    expect(controls.get_by_role("checkbox", name="Lamp 2: Fan")).to_be_visible()
    expect(controls.get_by_role("checkbox", name="Lamp 0: Spot")).to_be_visible()
    for name in names:
        expect(controls.get_by_role("button", name=f"Blink {name}")).to_be_visible()
    expect(blinks).to_have_count(len(names))

    panel = page.locator("espnow2mqtt-panel")
    panel.evaluate(
        """(panel) => {
            panel.states = {};
            const update = panel.willUpdate.bind(panel);
            panel.willUpdate = (changed) => {
                for (const name of ["switch.desk_panel_led", "light.lamp_1_dimmer"]) {
                    const said = (panel.states[name] ??= []);
                    const state = panel.hass.states[name]?.state;
                    if (said.at(-1) !== state) said.push(state);
                }
                update(changed);
            };
        }"""
    )
    for name, entity, states in (
        ("Desk panel: LED", "switch.desk_panel_led", "on,off,on"),
        ("Lamp 1: Dimmer", "light.lamp_1_dimmer", "off,on,off"),
    ):
        blink = controls.get_by_role("button", name=f"Blink {name}")
        blink.click()
        expect(blink).to_have_text("Blinks now")
        expect(blinks.last).to_be_disabled()
        expect(blink).to_have_text("Blink")
        expect(blinks.last).to_be_enabled()
        page.wait_for_function(
            """([panel, id, states]) => String(panel.states[id].slice(-3)) === states""",
            arg=[panel.element_handle(), entity, states],
        )
    # It chooses nothing
    assert not controls.get_by_role("checkbox", checked=True).count()


@pytest.fixture
def hall_automation(home):
    """An automation that toggles the LED of the desk panel after a press of the hall button."""
    config = {
        "alias": "LED with the button",
        "initial_state": True,  # also after a test that has turned it off
        "triggers": {
            "trigger": "event.received",
            "target": {"entity_id": "event.hall_button_button"},
            "options": {"event_type": ["press"]},
        },
        "actions": {"action": "switch.toggle", "target": {"entity_id": "switch.desk_panel_led"}},
    }
    home.save_automation("hall", config)
    yield config
    home.save_automation("hall", None)


def test_an_automation_moves_to_direct_control(page, hall_automation):
    links = card(page, "Direct control")
    offers = links.get_by_role("list", name="Automations").get_by_role("listitem")
    uses = r"LED with the button\s+It uses only Hall button: Button and Desk panel: LED"
    expect(offers).to_have_text([re.compile(uses)])
    offers.get_by_role("button", name="Not now").click()
    expect(links).to_be_hidden()
    page.get_by_role("button", name="Undo").click()
    offers.get_by_role("button", name="Move to direct control").click()

    dialog = page.get_by_role("dialog")
    expect(chosen_option(dialog.get_by_label("When this happens"))).to_have_text("Button: press")
    expect(dialog.get_by_role("checkbox", name="Desk panel: LED")).to_be_checked()
    toggle = dialog.get_by_role("group", name="Do this").get_by_role("button", name="Toggle")
    expect(toggle).to_have_attribute("aria-pressed", "true")
    expect(dialog).to_contain_text("instead of the automation LED with the button")
    expect(dialog).not_to_contain_text("also acts on Desk panel: LED then")
    dialog.get_by_role("button", name="Move").click()
    expect(dialog).to_be_hidden()
    expect(page.get_by_text("LED with the button is turned off").first).to_be_visible()
    expect(offers).to_have_count(0)
    rows = links.get_by_role("listitem")
    expect(rows).to_have_count(1)
    expect(rows).not_to_contain_text("also acts on Desk panel: LED then")
    # Then both act
    page.get_by_role("button", name="Undo").click()
    expect(rows).to_contain_text(
        "The automation LED with the button also acts on Desk panel: LED then."
    )
    expect(rows).to_contain_text("Both toggle, so nothing happens.")
    rows.get_by_role("button", name="Remove").click()
    expect(rows.get_by_role("button", name="Move to direct control")).to_be_visible()


def test_an_automation_that_does_the_same(page, hall_automation):
    open_device(page, "Hall button")
    links = card(page, "Direct control")
    dialog = page.get_by_role("dialog")
    links.get_by_role("button", name="Add").click()
    same = "The automation LED with the button also acts on Desk panel: LED then."
    expect(dialog).to_contain_text(same)
    dialog.get_by_label("When this happens").select_option("Button: hold")
    expect(dialog).not_to_contain_text(same)
    dialog.get_by_label("When this happens").select_option("Button: press")
    dialog.get_by_role("group", name="Do this").get_by_role("button", name="Turn on").click()
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()

    row = links.get_by_role("listitem")
    expect(row).to_contain_text(f"{same} Both act.")
    row.get_by_role("button", name="Keep both").click()
    expect(row).not_to_contain_text(same)
    page.get_by_role("button", name="Undo").click()
    expect(row).to_contain_text(same)
    # Nothing acts twice while the row is off
    row.get_by_role("switch", name="On").click()
    expect(row).not_to_contain_text(same)
    row.get_by_role("switch", name="On").click()
    row.get_by_role("button", name="Turn the automation off").click()
    expect(row).not_to_contain_text(same)
    row.get_by_role("button", name="Remove").click()
    expect(links.get_by_role("listitem")).to_have_count(0)


def test_an_automation_acts_also_if_a_condition_is_not_true(page, hall_automation):
    open_device(page, "Hall button")
    links = card(page, "Direct control")
    dialog = page.get_by_role("dialog")
    rows = links.get_by_role("listitem")
    then = "Otherwise only the automation acts."
    for number, button in enumerate(("Something is on or off", "At certain times"), start=1):
        links.get_by_role("button", name="Add").click()
        dialog.get_by_role("group", name="Only if").get_by_role("button", name=button).click()
        expect(dialog).to_contain_text(then)
        expect(dialog).not_to_contain_text("This takes its place.")
        dialog.get_by_role("button", name="Add").click()
        expect(dialog).to_be_hidden()
        expect(rows).to_have_count(number)
    timed = rows.filter(has_text="Only if it is between")
    looks = rows.filter(has_text="Only if Desk panel: LED is on")
    both = "Both toggle, so nothing happens if"
    expect(timed).to_contain_text(f"{both} it is between 10:00 PM and 6:00 AM. {then}")
    expect(looks).to_contain_text(f"{both} Desk panel: LED is on. {then}")
    # Each row has its own answer
    timed.get_by_role("button", name="Keep both").click()
    expect(timed).not_to_contain_text(then)
    expect(looks).to_contain_text(then)
    page.get_by_role("button", name="Undo").click()
    expect(timed).to_contain_text(then)

    # One without a condition takes the place of both
    links.get_by_role("button", name="Add").click()
    expect(dialog).to_contain_text("This takes its place.")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    expect(rows).to_have_count(1)
    rows.get_by_role("button", name="Remove").click()
    expect(rows.get_by_role("button", name="Move to direct control")).to_be_visible()


def test_a_row_can_be_off_for_a_while(page):
    open_device(page, "Hall button")
    links = card(page, "Direct control")
    links.get_by_role("button", name="Add").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    links.get_by_role("button", name="Add").click()
    dialog.get_by_label("When this happens").select_option("Button: hold")
    dialog.get_by_role("button", name="Add").click()
    expect(dialog).to_be_hidden()
    rows = links.get_by_role("listitem")
    expect(rows).to_have_count(2)  # the new one goes above the other, which moves its switch
    held, pressed = rows.filter(has_text="hold"), rows.filter(has_text="press")
    switch = pressed.get_by_role("switch", name="On")
    expect(switch).to_be_checked()
    expect(links).not_to_contain_text("Turned off for now")

    switch.click()
    expect(switch).not_to_be_checked()
    expect(pressed).to_contain_text("Turned off for now")
    expect(held).not_to_contain_text("Turned off for now")
    expect(held.get_by_role("switch", name="On")).to_be_checked()
    # It stays where it was
    expect(rows).to_have_text([re.compile("hold"), re.compile("press")])

    # A change keeps it off, and so does taking back that it was removed
    pressed.get_by_role("button", name="Change").click()
    expect(dialog).to_contain_text("This is turned off for now, and stays off.")
    dialog.get_by_role("group", name="Do this").get_by_role("button", name="Turn on").click()
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    expect(pressed).to_have_text(re.compile(r"Turn on\s+Desk panel: LED\s+Turned off for now"))
    pressed.get_by_role("button", name="Remove").click()
    expect(rows).to_have_count(1)
    page.get_by_role("button", name="Undo").click()
    expect(pressed).to_contain_text("Turned off for now")

    # Home Assistant keeps it, so it is the same on a page that opens later
    page.reload()
    expect(pressed).to_contain_text("Turned off for now")
    expect(switch).not_to_be_checked()
    switch.click()
    expect(switch).to_be_checked()
    expect(links).not_to_contain_text("Turned off for now")

    for _ in range(2):
        count = rows.count()
        rows.first.get_by_role("button", name="Remove").click()
        expect(rows).to_have_count(count - 1)


def test_a_row_says_if_its_device_is_silent(page):
    with_data(
        page,
        """(data) => {
            const named = (name) => data.devices.find((d) => d.name === name);
            const [source, target] = [named("Hall button").mac, named("Desk panel").mac];
            const link = { source, trigger: "button", when: "press", target, control: "led" };
            data.bridges[0].links = [{ ...link, command: "TOGGLE", works: true, new_key: false }];
            named("Desk panel").quiet = true;
            return data;
        }""",
    )
    row = card(page, "Direct control").get_by_role("listitem")
    expect(row).to_contain_text("Desk panel is silent, so this does nothing until it is back.")
    expect(row.get_by_role("button", name="Change")).to_be_visible()


def test_the_user_decides_what_a_device_may_read(page):
    open_device(page, "Desk panel")
    requests = card(page, "Waiting for your permission").get_by_role("listitem")
    expect(requests).to_have_count(2)
    requests.filter(has_text="sun.sun").get_by_role("button", name="Allow", exact=True).click()
    expect(requests).to_have_count(1)
    requests.get_by_role("button", name="Don't allow").click()

    decisions = card(page, "Permissions").get_by_role("listitem")
    expect(decisions.filter(has_text="sun.sun")).to_have_text(re.compile(r"^\s*May\s+read"))
    expect(decisions.filter(has_text="light.desk")).to_have_text(re.compile(r"^\s*May not\s+read"))


def test_the_user_decides_if_a_device_may_fire_an_event(page):
    with_data(
        page,
        """(data) => {
            const button = data.devices.find((d) => d.name === "Hall button");
            const ring = ["action", "homeassistant.event", "esphome.doorbell"];
            button.requests = [ring];
            button.decisions = [[["action", "homeassistant.event", "esphome.alarm"], false]];
            const call = { type: "call", mac: button.mac, name: "Hall button" };
            const event = { ...call, detail: "homeassistant.event", message: "esphome.doorbell" };
            data.activity = [
                { ...event, time: "2026-01-01T10:00:02+00:00", result: "ran" },
                { ...event, time: "2026-01-01T10:00:01+00:00", result: "asked" },
                { ...event, time: "2026-01-01T10:00:00+00:00", result: "failed" },
            ];
            return data;
        }""",
    )
    activity = card(page, "Recent activity")
    expect(activity).to_contain_text("Hall button fired the event esphome.doorbell")
    expect(activity).to_contain_text("Hall button asked to fire the event esphome.doorbell")
    expect(activity).to_contain_text("but a template in it failed. The log says why")
    open_device(page, "Hall button")
    request = card(page, "Waiting for your permission").get_by_role("listitem")
    expect(request).to_contain_text("Allow Hall button to fire the event esphome.doorbell?")
    decision = card(page, "Permissions").get_by_role("listitem")
    expect(decision).to_have_text(re.compile(r"^\s*May not\s+fire the event\s+esphome\.alarm"))


def test_without_the_bridge_nothing_pairs_and_a_device_only_leaves_home_assistant(page, bridge):
    bridge("offline")
    try:
        expect(card(page, "ESP-NOW Bridge")).to_contain_text("may only be restarting")
        expect(page.get_by_role("button", name="Pair new device")).to_be_disabled()
        open_device(page, "Hall button")
        page.get_by_role("alert").get_by_role("link", name="What to do").click()
        open_device(page, "Hall button")
        page.get_by_role("button", name="Forget device").click()
        dialog = page.get_by_role("dialog")
        expect(dialog).to_contain_text("Remove Hall button from Home Assistant?")
        expect(dialog).to_contain_text("The bridge is offline")
        dialog.get_by_role("button", name="Cancel").click()
        expect(dialog).to_be_hidden()
    finally:
        bridge("online")
    page.get_by_role("button", name="Back").click()
    expect(page.get_by_role("button", name="Pair new device")).to_be_enabled()


def test_the_led_of_the_bridge(page):
    # The simulated bridge isn't in ESPHome's integration, so this answers in its place
    panel = page.locator("espnow2mqtt-panel")
    without, setting = panel.evaluate(
        """async (panel) => {
            const data = panel._data;
            const shown = [];
            for (const can_set of [false, true]) {
                const led = { can_set, pin: null, inverted: false };
                panel._data = { ...data, bridges: data.bridges.map((b) => ({ ...b, led })) };
                panel._dialog = { kind: "settings", bridge: "bridge" };
                await panel.updateComplete;
                shown.push(panel.renderRoot.querySelector(".setting")?.innerText ?? null);
                if (!can_set) panel._close();
            }
            panel.calls = [];
            panel._call = async (type, values) => {
                panel.calls.push([type, values]);
                if (values.pin === 9) throw new Error("The BOOT button needs this pin");
            };
            panel.renderRoot.querySelector(".setting button").click();
            return shown;
        }"""
    )
    assert "LED" not in without
    assert "Not set up" in setting
    dialog = page.get_by_role("dialog")
    dialog.get_by_label("Pin (").fill("9")
    dialog.get_by_role("button", name="Blink and save").click()
    expect(dialog.get_by_role("alert")).to_have_text("The BOOT button needs this pin")

    # It lights up when the pin is low, so it is on after the first try
    dialog.get_by_label("Pin (").fill("8")
    dialog.get_by_role("button", name="Blink and save").click()
    expect(dialog).to_contain_text("Is the LED off now?")
    dialog.get_by_role("button", name="No, it's on").click()
    dialog.get_by_role("button", name="Yes, it's off").click()
    expect(dialog).to_be_hidden()

    # The same pin again keeps what is known about it
    panel.evaluate("(panel) => panel._openLed({ name: 'bridge', led: { pin: 8, inverted: true } })")
    dialog.get_by_role("button", name="Blink and save").click()
    dialog.get_by_role("button", name="It didn't blink").click()
    expect(dialog.get_by_role("alert")).to_contain_text("another number")
    expect(dialog.get_by_label("Pin (")).to_have_value("")
    expect(dialog.get_by_role("button", name="Remove")).to_be_hidden()
    calls = [
        (values["pin"], values.get("inverted"))
        for _, values in panel.evaluate("(panel) => panel.calls")
    ]
    assert calls == [(9, False), (8, False), (8, True), (8, True), (None, None)]


def test_a_bridge_on_wifi_can_use_its_cable(page):
    panel = page.locator("espnow2mqtt-panel")
    shown = panel.evaluate(
        """async (panel) => {
            const data = panel._data;
            const shown = [];
            for (const values of [{ can_use_cable: false }, { can_use_cable: true, online: false },
                                  { can_use_cable: true }]) {
                panel._data = { ...data, bridges: data.bridges.map((b) => ({ ...b, ...values })) };
                panel._dialog = { kind: "settings", bridge: "bridge" };
                await panel.updateComplete;
                const settings = [...panel.renderRoot.querySelectorAll(".setting")];
                shown.push(settings.some((s) => s.innerText.includes("USB cable")));
                if (!shown.at(-1)) panel._close();
            }
            return shown;
        }"""
    )
    assert shown == [False, False, True]
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Use it").click()
    expect(dialog).to_contain_text("Add a USB bridge")
    panel.evaluate("(panel) => (panel._go = (path) => (panel.went = path))")
    dialog.get_by_role("button", name="Open the settings").click()
    assert panel.evaluate("(panel) => panel.went") == "/config/integrations/integration/espnow2mqtt"


def test_a_bridge_on_its_cable_can_use_wifi(page):
    with_data(
        page,
        """(data) => {
            const { mac } = data.bridges[0];
            data.usb = [{ id: "sub", entry_id: "entry", mac, state: "connected", can_use_wifi: true }];
            data.has_mqtt_login = true;
            return data;
        }""",
    )
    panel = page.locator("espnow2mqtt-panel")
    panel.evaluate(
        """(panel) => {
            const steps = [
                { flow_id: "7", type: "menu" }, { type: "form" }, { type: "progress" },
                { type: "form", errors: { base: "no_mqtt" }, description_placeholders: { detail: "It says no" } }, {},
                { flow_id: "8", type: "menu" }, { type: "form" }, { type: "progress_done" },
                { type: "abort", reason: "uses_wifi" },
            ];
            panel.asked = [];
            const callApi = async (...call) => {
                panel.asked.push(call);
                return steps.shift();
            };
            const own = panel.hass;
            const quiet = () => Object.defineProperty(panel, "hass", {
                configurable: true, get: () => ({ ...own, callApi }), set: () => {},
            });
            quiet();
        }"""
    )
    card(page, "ESP-NOW Bridge").get_by_role("button", name="Settings").click()
    dialog = page.get_by_role("dialog")
    dialog.locator(".setting").filter(has_text="Works anywhere").get_by_role("button").click()
    dialog.get_by_label("Name of the Wi-Fi").fill("Attic")
    dialog.get_by_label("Password", exact=True).fill("correct horse")
    dialog.get_by_role("button", name="Use Wi-Fi").click()
    expect(dialog.get_by_role("status")).to_contain_text("Leave it plugged in")
    expect(dialog.get_by_label("Broker")).to_have_count(0)
    expect(dialog.get_by_role("alert")).to_contain_text("can't connect to MQTT: It says no.")
    # The login of an earlier bridge is in the settings
    expect(dialog.get_by_role("alert")).to_contain_text("select Reconfigure")
    dialog.get_by_role("button", name="Use Wi-Fi").click()
    expect(dialog).to_contain_text("unplug it")
    asked = panel.evaluate("(panel) => panel.asked")
    path = "config/config_entries/subentries/flow"
    assert asked[:5] == [
        ["POST", path, {"handler": ["entry", "usb_bridge"], "subentry_id": "sub"}],
        ["POST", f"{path}/7", {"next_step_id": "wifi"}],
        ["POST", f"{path}/7", {"ssid": "Attic", "password": "correct horse"}],
        ["GET", f"{path}/7", None],
        ["DELETE", f"{path}/7", None],
    ]
    assert len(asked) == 9
    assert "correct horse" not in panel.evaluate("(panel) => JSON.stringify(panel._dialog)")


def test_the_first_bridge_on_wifi_asks_for_its_mqtt_login(page):
    with_data(
        page,
        """(data) => {
            const { mac } = data.bridges[0];
            data.usb = [{ id: "sub", entry_id: "entry", mac, state: "connected", can_use_wifi: true }];
            data.has_mqtt_login = false;
            return data;
        }""",
    )
    panel = page.locator("espnow2mqtt-panel")
    panel.evaluate(
        """(panel) => {
            const steps = [
                { flow_id: "7", type: "menu" }, { type: "form", step_id: "login" },
                { type: "form", step_id: "wifi" }, { type: "progress" },
                { type: "form", step_id: "login", errors: { base: "no_mqtt" },
                  description_placeholders: { detail: "It says no" } }, {},
                { flow_id: "8", type: "menu" }, { type: "form", step_id: "login" },
                { type: "form", step_id: "wifi" }, { type: "abort", reason: "uses_wifi" },
            ];
            panel.asked = [];
            const callApi = async (...call) => {
                panel.asked.push(call);
                return steps.shift();
            };
            const own = panel.hass;
            Object.defineProperty(panel, "hass", {
                configurable: true, get: () => ({ ...own, callApi }), set: () => {},
            });
        }"""
    )
    card(page, "ESP-NOW Bridge").get_by_role("button", name="Settings").click()
    dialog = page.get_by_role("dialog")
    dialog.locator(".setting").filter(has_text="Works anywhere").get_by_role("button").click()
    dialog.get_by_label("Name of the Wi-Fi").fill("Attic")
    dialog.get_by_label("Password", exact=True).fill("correct horse")
    expect(dialog.get_by_label("Port")).to_have_value("1883")
    dialog.get_by_label("User name").fill("bridges")
    dialog.get_by_label("Password for MQTT").fill("battery staple")
    dialog.get_by_role("button", name="Use Wi-Fi").click()
    alert = dialog.get_by_role("alert")
    expect(alert).to_contain_text("can't connect to MQTT: It says no.")
    expect(alert).not_to_contain_text("Reconfigure")  # the fields are here
    dialog.get_by_label("Broker").fill(" 192.0.2.7 ")
    dialog.get_by_role("button", name="Use Wi-Fi").click()
    expect(dialog).to_contain_text("unplug it")
    asked = panel.evaluate("(panel) => panel.asked")
    path = "config/config_entries/subentries/flow"
    login = {"port": 1883, "username": "bridges", "password": "battery staple"}
    assert asked == [
        ["POST", path, {"handler": ["entry", "usb_bridge"], "subentry_id": "sub"}],
        ["POST", f"{path}/7", {"next_step_id": "wifi"}],
        ["POST", f"{path}/7", login],
        ["POST", f"{path}/7", {"ssid": "Attic", "password": "correct horse"}],
        ["GET", f"{path}/7", None],
        ["DELETE", f"{path}/7", None],
        ["POST", path, {"handler": ["entry", "usb_bridge"], "subentry_id": "sub"}],
        ["POST", f"{path}/8", {"next_step_id": "wifi"}],
        ["POST", f"{path}/8", {"host": "192.0.2.7", **login}],
        ["POST", f"{path}/8", {"ssid": "Attic", "password": "correct horse"}],
    ]
    assert "staple" not in panel.evaluate("(panel) => JSON.stringify(panel._dialog)")


def test_the_antenna_of_the_bridge(page):
    panel = page.locator("espnow2mqtt-panel")
    shown = panel.evaluate(
        """async (panel) => {
            const data = panel._data;
            const shown = [];
            for (const [can_set, low, high] of [
                [false, [], []], [true, [], []], [true, [3], [14]], [true, [3, 14], []], [true, [5], []],
            ]) {
                const antenna = { can_set, low, high };
                panel._data = { ...data, bridges: data.bridges.map((b) => ({ ...b, antenna })) };
                panel._dialog = { kind: "settings", bridge: "bridge" };
                await panel.updateComplete;
                const settings = [...panel.renderRoot.querySelectorAll(".setting")];
                shown.push(settings.find((s) => s.innerText.includes("Antenna"))?.innerText ?? "");
                panel._close();
            }
            panel.calls = [];
            panel._call = async (type, values) => {
                panel.calls.push([type, values.low, values.high]);
                if (values.high[0] === 9) throw new Error("The BOOT button needs this pin");
            };
            panel._openAntenna({ name: "bridge", antenna: { low: [], high: [] } });
            return shown;
        }"""
    )
    assert shown[0] == ""
    for text, part in zip(
        shown[1:], ("a socket", "External", "Built-in", "Pin 5 is low"), strict=True
    ):
        assert part in text
    dialog = page.get_by_role("dialog")
    save = dialog.get_by_role("button", name="Try and save")
    expect(dialog.get_by_role("button", name="Remove")).to_be_hidden()
    expect(dialog.get_by_label("External antenna")).to_be_checked()
    save.click()
    expect(dialog).to_be_hidden()

    # What the bridge has now
    open_with = (
        "(panel, [low, high]) => panel._openAntenna({ name: 'bridge', antenna: { low, high } })"
    )
    panel.evaluate(open_with, [[3], [14]])
    dialog.get_by_label("Built-in antenna").check()
    save.click()
    expect(dialog).to_be_hidden()
    panel.evaluate(open_with, [[3, 14], []])
    expect(dialog.get_by_label("Built-in antenna")).to_be_checked()
    dialog.get_by_label("Board").select_option("Waveshare ESP32-C5-Zero")
    dialog.get_by_label("External antenna").check()
    save.click()
    expect(dialog).to_be_hidden()

    panel.evaluate(open_with, [[5], []])
    expect(dialog.get_by_label("Board")).to_have_value("-1")
    expect(dialog.get_by_label("Pin that")).to_have_value("5")
    expect(dialog.get_by_label("Low for")).to_be_checked()
    save.click()
    expect(dialog).to_be_hidden()
    panel.evaluate(open_with, [[5], []])
    dialog.get_by_label("Pin that").fill("9")
    dialog.get_by_label("High for").check()
    save.click()
    expect(dialog.get_by_role("alert")).to_have_text("The BOOT button needs this pin")
    dialog.get_by_role("button", name="Remove").click()
    expect(dialog).to_be_hidden()
    assert [pins for _, *pins in panel.evaluate("(panel) => panel.calls")] == [
        [[3], [14]],
        [[3, 14], []],
        [[], [26]],
        [[5], []],
        [[], [9]],
        [[], []],
    ]


def test_a_color_led_of_the_bridge(page):
    panel = page.locator("espnow2mqtt-panel")
    panel.evaluate(
        """(panel) => {
            panel.calls = [];
            panel._call = async (type, values) => void panel.calls.push([type, values]);
            panel._openLed({
                name: "bridge",
                led: { can_set: true, can_set_color: true, pin: null, inverted: false, color: false },
            });
        }"""
    )
    dialog = page.get_by_role("dialog")
    dialog.get_by_label("Pin (").fill("8")
    dialog.get_by_role("button", name="Blink and save").click()
    dialog.get_by_role("button", name="It didn't blink").click()
    expect(dialog.get_by_role("alert")).to_contain_text("or it has a color LED")

    dialog.get_by_label("Pin (").fill("8")
    dialog.get_by_label("It is a color LED").check()
    dialog.get_by_role("button", name="Blink and save").click()
    expect(dialog).to_contain_text("Is the LED off now?")
    expect(dialog.get_by_role("button", name="No, it's on")).to_be_hidden()
    dialog.get_by_role("button", name="Yes, it's off").click()
    expect(dialog).to_be_hidden()
    calls = [(v["pin"], v.get("color")) for _, v in panel.evaluate("(panel) => panel.calls")]
    assert calls == [(8, False), (None, None), (8, True)]


def with_data(page: Page, change: str):
    """Change what the page gets from Home Assistant, for what the simulated bridge doesn't have."""
    panel = page.locator("espnow2mqtt-panel")
    panel.evaluate(
        f"""(panel) => {{
            const receive = panel._receive.bind(panel);
            const change = {change};
            let last = panel._data;
            panel._receive = (data) => {{
                last = data;
                receive(change(structuredClone(data)) ?? data);
            }};
            panel.again = () => panel._receive(last);  // when the change depends on something new
            panel.again();
            panel.calls = [];
            panel._call = async (type, values) => void panel.calls.push([type, values]);
        }}"""
    )
    return panel


def add_bridge(**changes) -> str:
    """For with_data. A second bridge that is like the first, except for the changes."""
    second = json.dumps({"name": "garage", "mac": "3485180d0e0f", "title": "Garage", **changes})
    return f"(data) => {{ data.bridges.push({{ ...data.bridges[0], ...{second} }}); return data; }}"


def test_the_backup_key(page):
    # The simulated bridge never asked for a key, so Home Assistant has made none
    panel = with_data(
        page,
        "(data) => { data.has_backup_key = true; data.bridges[0].backup_state = 'unreadable'; return data; }",
    )
    panel.evaluate("(panel) => { delete panel._call; }")
    page.get_by_role("button", name="Pair new device").click()
    dialog = page.get_by_role("dialog")
    expect(dialog).to_contain_text("only if you enter it before you pair a device")
    expect(dialog.get_by_role("button", name="Pair anyway")).to_be_visible()
    dialog.get_by_role("button", name="Enter the key").click()
    key = dialog.get_by_label("Backup key")
    key.fill("hello")
    dialog.get_by_role("button", name="Use this key").click()
    expect(dialog.get_by_role("alert")).to_contain_text("This is not a backup key")
    earlier = base64.b64encode(bytes(range(32))).decode()
    key.fill(earlier)
    dialog.get_by_role("button", name="Use this key").click()
    expect(dialog).to_be_hidden()

    card(page, "ESP-NOW Bridge").get_by_role("button", name="Settings").click()
    dialog.locator(".setting").filter(has_text="Backup key").get_by_role("button").click()
    dialog.get_by_role("button", name="Copy key").click()
    expect(dialog.get_by_role("button", name="Copied")).to_be_visible()
    # Without HTTPS, a browser lets no page copy
    page.evaluate("() => Object.defineProperty(navigator, 'clipboard', { value: undefined })")
    dialog.get_by_role("button", name="Copied").click()
    expect(key).to_have_value(earlier)
    dialog.get_by_role("button", name="Use another key").click()
    expect(dialog.get_by_role("heading", name="Use another backup key")).to_be_visible()


LONG_AGO = "2026-01-01T00:00:00+00:00"


@pytest.mark.parametrize(
    ("changes", "text"),
    [
        ({"backup_state": "on"}, None),
        # The key is in its YAML
        ({"backup_state": "on", "backup_error": "Change it there"}, None),
        ({"backup_state": "off"}, "This bridge has no backup"),
        ({"backup_state": "off", "since": "2126-01-01T00:00:00+00:00"}, None),  # it gets the key now
        ({"backup_state": "off", "backup_error": "It can't write"}, "The backup doesn't work It can't write."),
        ({"backup_state": "failed"}, "The backup doesn't work If this bridge breaks"),
        ({"backup_state": "none", "health": {"devices": 0}}, "This bridge doesn't know your 5 devices"),
    ],
)  # fmt: skip
def test_the_card_mentions_the_backup_only_if_something_is_wrong(page, changes, text):
    changes = {"since": LONG_AGO, **changes}
    with_data(
        page,
        f"(data) => {{ data.has_backup_key = true; Object.assign(data.bridges[0], {json.dumps(changes)}); return data; }}",
    )
    bridge_card = card(page, "ESP-NOW Bridge")
    expect(bridge_card).to_contain_text("Online")
    if text:
        expect(bridge_card.locator(".offer")).to_contain_text(text)
    else:
        expect(bridge_card.locator(".offer")).to_be_hidden()


def test_a_dead_bridge_is_replaced_step_by_step(page, bridge):
    bridge("offline")
    try:
        bridge_card = card(page, "ESP-NOW Bridge")
        # A short break is no reason to worry
        expect(bridge_card).to_contain_text("may only be restarting")
        panel = with_data(
            page,
            """(data) => {
                if (!data.bridges[0].online) data.bridges[0].offline_since = data.bridges[0].since = panel.since;
                return Object.assign(data, panel.more?.(data));
            }""",
        )
        three_hours = "new Date(Date.now() - 3 * 3600e3).toISOString()"
        panel.evaluate(f"(panel) => {{ panel.since = {three_hours}; panel.again(); }}")
        expect(bridge_card).to_contain_text("Offline for 3 h")
        expect(bridge_card).to_contain_text("5 devices can't report until the bridge is back")
        expect(bridge_card).to_contain_text("Check its power and Wi-Fi")
        expect(bridge_card).to_contain_text("a new bridge gets its devices back from the backup")
        bridge_card.get_by_role("button", name="Replace").click()
        dialog = page.get_by_role("dialog")
        expect(dialog).to_contain_text("This window shows when it does")
        panel.evaluate(
            "(panel) => { panel._found = { new: { mac: '3485180d0e0f', name: 'ESP-NOW Bridge 0d0e0f' } }; }"
        )
        expect(dialog).to_contain_text("Home Assistant has found ESP-NOW Bridge 0d0e0f")
        expect(dialog.get_by_role("link", name="Add")).to_be_visible()

        # It takes the name of the old one
        panel.evaluate(
            """(panel) => {
                panel._found = {};
                panel.more = (data) => { data.bridges[0].mac = "3485180d0e0f"; data.bridges[0].backup_state = "none"; };
            }"""
        )
        bridge("online")
        expect(dialog).to_contain_text("The new bridge is connected")
        restore = """(panel, [missing, done]) => {
            const at = new Date().toISOString();
            panel.more = (data) => {
                const macs = data.devices.map((d) => d.mac).slice(0, missing);
                Object.assign(data.bridges[0], {
                    mac: "3485180d0e0f", restore: { at, done_at: done ? at : null, missing: macs },
                });
            };
            panel.again();
        }"""
        panel.evaluate(restore, [5, False])
        expect(dialog).to_contain_text("5 devices aren't back yet")
        expect(dialog).to_contain_text("and 1 more")
        expect(dialog).to_contain_text("You don't have to pair them")
        panel.evaluate(restore, [1, False])
        expect(dialog).to_contain_text("1 device isn't back yet")
        panel.evaluate(restore, [0, True])
        expect(dialog).to_contain_text("All devices are back")
        dialog.get_by_role("button", name="Done").click()
        expect(bridge_card).to_contain_text("All devices are back")
    finally:
        bridge("online")


def test_a_bridge_that_still_works_is_replaced(page, bridge):
    panel = with_data(
        page,
        """(data) => {
            // It has replaced another one itself, some days ago
            const at = new Date(Date.now() - 86400e3).toISOString();
            Object.assign(data.bridges[0], { backup_state: "on", restore: { at, done_at: null, missing: [] } });
            return Object.assign(data, panel.more?.(data));
        }""",
    )
    bridge_card = card(page, "ESP-NOW Bridge")
    bridge_card.get_by_role("button", name="Settings").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Replace").click()
    expect(dialog.get_by_role("heading")).to_have_text("Replace ESP-NOW Bridge")
    expect(dialog).to_contain_text("It is still on. This window shows when it is off.")
    expect(dialog).to_contain_text("Its devices come back by themselves")
    try:
        bridge("offline")
        expect(dialog).to_contain_text("It is off now.")
        panel.evaluate(
            """(panel) => {
                panel.more = (data) => {
                    Object.assign(data.bridges[0], { mac: "3485180d0e0f", restore: null, backup_state: "none" });
                };
            }"""
        )
        bridge("online")
        expect(dialog).to_contain_text("The new bridge is connected")
    finally:
        bridge("online")


def test_a_bridge_that_comes_back_needs_no_replacement(page, bridge):
    bridge("offline")
    try:
        with_data(
            page,
            f"(data) => {{ Object.assign(data.bridges[0], {{ since: '{LONG_AGO}', offline_since: null, backup_state: 'off' }}); return data; }}",
        )
        bridge_card = card(page, "ESP-NOW Bridge")
        expect(bridge_card).to_contain_text("If it is broken, you need a new one")
        bridge_card.get_by_role("button", name="Replace").click()
        dialog = page.get_by_role("dialog")
        expect(dialog).to_contain_text("Pair the devices again, because this bridge has no backup")
        bridge("online")
        expect(dialog).to_contain_text("The bridge is back")
    finally:
        bridge("online")


def test_a_device_pairs_with_the_bridge_that_the_user_chooses(page):
    panel = with_data(page, add_bridge())
    expect(card(page, "Garage")).to_contain_text("Online")
    page.get_by_role("button", name="Pair new device").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_label("Bridge").select_option("Garage")
    dialog.get_by_role("button", name="Start pairing").click()
    expect(dialog.get_by_label("Bridge")).to_be_disabled()  # until that bridge answers
    assert panel.evaluate("(panel) => panel.calls") == [["pair", {"bridge": "garage", "code": ""}]]


@pytest.mark.parametrize(
    ("result", "text"),
    [
        ({"status": "timeout"}, "No device asked to pair within 2 minutes"),
        ({"status": "timeout", "device": "a10203040506"}, "A1:02:03:04:05:06 didn't finish pairing"),
        ({"status": "refused", "message": "TooFarAway"}, "Hold it within about a meter"),
        ({"status": "paired", "device": "a10203040506", "message": "BadName"}, "can't use its description: BadName"),
        ({"status": "idle"}, "Pairing was stopped"),
    ],
)  # fmt: skip
def test_it_says_how_pairing_ended(page, result, text):
    panel = with_data(
        page,
        "(data) => { data.bridges[0].pairing = panel.pairing ?? data.bridges[0].pairing; return data; }",
    )

    def pairing(**state) -> None:
        state = {"until": None, "device": None, "message": "", **state}
        panel.evaluate("(panel, state) => { panel.pairing = state; panel.again(); }", state)

    pairing(status="idle")
    page.get_by_role("button", name="Pair new device").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Start pairing").click()
    pairing(status="open")
    expect(dialog).to_contain_text("Looking for a device")
    pairing(**result)
    expect(dialog).to_contain_text(text)
    dialog.get_by_role("button", name="Close").click()
    expect(dialog).to_be_hidden()


def test_a_bridge_that_is_gone_can_be_removed(page):
    panel = with_data(page, add_bridge(online=False, since=LONG_AGO))
    garage = card(page, "Garage")
    expect(garage).to_contain_text("No device uses this bridge")
    garage.get_by_role("button", name="Remove").click()
    dialog = page.get_by_role("dialog")
    expect(dialog).to_contain_text("Remove Garage?")
    dialog.get_by_role("button", name="Remove").click()
    expect(dialog).to_be_hidden()
    assert panel.evaluate("(panel) => panel.calls") == [["remove_bridge", {"name": "garage"}]]


def test_without_a_bridge_it_leads_to_the_guide(page):
    with_data(page, "(data) => ({ ...data, bridges: [], devices: [] })")
    expect(page.get_by_role("heading", name="No bridge yet")).to_be_visible()
    guide = page.get_by_role("link", name="Set up a bridge")
    expect(guide).to_have_attribute("href", re.compile("/bridges$"))


def test_a_device_that_is_not_paired(page):
    page.goto("/espnow2mqtt/device/a1ffffffffff")
    expect(page.get_by_role("heading", name="This device is not paired")).to_be_visible()
    page.get_by_role("button", name="Show all devices").click()
    expect(device_row(page, "Mailbox")).to_be_visible()


def test_an_update_of_a_device_that_failed(page):
    panel = with_data(
        page,
        """(data) => {
            const device = data.devices.find((d) => d.name === "Mailbox");
            const problem = "The device didn't answer";
            device.update = { installed: "1", latest: "2", in_progress: false, percent: null, problem };
            return data;
        }""",
    )
    expect(page.get_by_text("The update to 2 failed. The device didn't answer.")).to_be_visible()
    open_device(page, "Mailbox")
    expect(page.get_by_text("The device still runs 1.")).to_be_visible()
    page.get_by_role("button", name="Try again").click()
    calls = panel.evaluate("(panel) => panel.calls")
    assert [kind for kind, _ in calls] == ["install"]


def test_it_installs_an_update_of_the_bridge(page, bridge, home):
    def firmware(state: str, **attributes) -> None:
        versions = {"installed_version": "0.8.3", "latest_version": "0.9.0"}
        home.post(
            "/api/states/update.bridge",
            json={"state": state, "attributes": {**versions, "in_progress": False, **attributes}},
        )

    firmware("off")
    panel = with_data(
        page, "(data) => { data.bridges[0].update_entity = 'update.bridge'; return data; }"
    )
    bridge_card = card(page, "ESP-NOW Bridge")
    expect(bridge_card.get_by_role("button", name="Install")).to_be_hidden()
    # Home Assistant looks when the page opens, so nobody has to ask for it
    expect(bridge_card.get_by_role("button", name=re.compile("updates"))).to_have_count(0)
    firmware("on")
    expect(bridge_card).to_contain_text("Version 0.9.0 is available")

    # The simulated bridge has no entity that can install
    panel.evaluate(
        "(panel) => { panel.hass.callService = async (...call) => void panel.calls.push(call); }"
    )
    bridge_card.get_by_role("button", name="Install").click()
    call = ["update", "install", {"entity_id": "update.bridge"}]
    assert panel.evaluate("(panel) => panel.calls") == [call]
    firmware("on", in_progress=True, update_percentage=40)
    expect(bridge_card).to_contain_text("Installing version 0.9.0")
    bridge("offline")
    try:
        expect(bridge_card).to_contain_text("restarts with its new version")
        expect(bridge_card).not_to_contain_text("Check its power")
    finally:
        bridge("online")
    firmware("off", installed_version="0.9.0")
    expect(bridge_card).not_to_contain_text("0.9.0 is")


def test_the_page_helps_to_find_a_good_place(page, bridge):
    bridge("back")  # another test may have looked for a place too
    open_device(page, "Desk panel")
    page.get_by_role("button", name="Find a good place").click()
    dialog = page.get_by_role("dialog")
    expect(dialog.locator(".reading")).to_have_text(re.compile(r"Excellent\s*-4\d dBm"))
    expect(dialog).to_contain_text(re.compile(r"Answered\s*\d of \d checks"))
    expect(dialog.locator(".readings i")).to_have_count(2)
    page.locator("espnow2mqtt-panel").evaluate(
        "(panel) => { panel._dialog = { ...panel._dialog, heardAt: 0 }; }"
    )
    expect(dialog).to_contain_text("It doesn't answer now")
    dialog.get_by_role("button", name="Done").click()
    expect(dialog).to_be_hidden()
    page.go_back()

    open_device(page, "Garden sensor")
    page.get_by_role("button", name="Find a good place").click()
    expect(dialog).to_contain_text("press its button")
    expect(dialog.locator(".reading")).to_contain_text("Good")
    expect(dialog).not_to_contain_text("Answered")
    expect(dialog.get_by_label("Check the signal")).to_have_count(0)  # nobody asks it


def test_a_connection_can_be_tried_while_looking_for_a_good_place(page):
    find = page.get_by_role("button", name="Find a good place")
    dialog = page.get_by_role("dialog")
    choice = dialog.get_by_label("Try a connection")
    open_device(page, "Desk panel")
    find.click()
    expect(dialog.get_by_label("Check the signal")).to_be_visible()
    expect(choice).to_have_count(0)  # nothing helps the relay itself
    dialog.get_by_role("button", name="Done").click()

    page.go_back()
    change = "data.devices.forEach((d) => (d.awake = true)); return data;"
    panel = with_data(page, f"(data) => {{ {change} }}")
    device_row(page, "Garden sensor").click()
    find.click()
    expect(choice.get_by_role("option")).to_have_text(
        ["Automatic", "Straight to the bridge", "Through Desk panel"]
    )
    expect(choice).to_have_value("")
    choice.select_option("Straight to the bridge")
    # It shows nothing of the relay, and says why
    expect(dialog).to_contain_text("It doesn't reach the bridge without a relay here.")
    expect(dialog).to_contain_text("Waiting for the first answer")
    choice.select_option("Through Desk panel")
    expect(dialog).not_to_contain_text("Waiting for the first answer")
    expect(dialog).not_to_contain_text("It doesn't reach")
    dialog.get_by_label("Check the signal").select_option("Once a second")
    page.wait_for_function("(panel) => panel._dialog.perSecond === 1", arg=panel.element_handle())
    expect(choice).to_have_value(panel.evaluate("(panel) => panel._dialog.way"))

    # The device keeps its own connection
    dialog.get_by_role("button", name="Done").click()
    assert panel.evaluate("(panel) => panel._data.devices.every((d) => !d.connection)")
    find.click()
    expect(choice).to_have_value("")


def test_the_answers_say_how_good_a_place_is_behind_a_relay_that_can_not_measure(page):
    change = "data.devices.forEach((d) => (d.awake = true)); return data;"
    panel = with_data(page, f"(data) => {{ {change} }}")
    open_device(page, "Garden sensor")
    page.get_by_role("button", name="Find a good place").click()
    dialog = page.get_by_role("dialog")
    expect(dialog.locator(".reading")).to_contain_text("dBm")

    def hear(answers, asked=10, relay_rssi=None):
        panel.evaluate(
            """(panel, [answers, asked, relay_rssi]) => {
                const relay = panel._data.devices.find((d) => d.name === "Desk panel");
                panel._stopAsking();
                panel._data.devices.find((d) => d.name === "Desk panel").model = "ESP8266";
                const heard = { rssi: -50, route: relay.name, relay: relay.mac, relay_rssi };
                panel._receivePlace({ heard, asked, answers, per_second: 2, can_try: true });
            }""",
            [answers, asked, relay_rssi],
        )

    panel.evaluate("(panel) => { panel._dialog = { ...panel._dialog, readings: [] }; }")
    reading = dialog.locator(".reading")
    hear(2, asked=2)
    expect(dialog).to_contain_text(re.compile(r"Answered\s*2 of 2 checks"))
    for answers, word in ((10, "Good"), (9, "Good"), (8, "Fair"), (5, "Weak")):
        hear(answers)
        expect(reading).to_have_text(re.compile(rf"^\s*{word}\s*{answers} of 10 checks\s*$"))
    expect(dialog).to_contain_text(re.compile(r"Answered\s*5 of the last 10 checks"))
    expect(dialog).to_contain_text("which can't measure how well it hears this device")
    expect(dialog).to_contain_text("each bar shows how many of the last 10 checks were answered")
    expect(dialog).to_contain_text("It gets higher when more checks are answered")
    heights = dialog.locator(".readings i").evaluate_all("(all) => all.map((i) => i.style.height)")
    assert heights == ["100%", "100%", "90%", "80%", "50%"]

    # The signal is better than that, once it is there
    hear(9, relay_rssi=-65)
    expect(reading).to_have_text(re.compile(r"^\s*Good\s*-65 dBm\s*$"))
    expect(dialog).to_contain_text("It gets higher with a better signal")


def test_an_older_bridge_can_not_try_a_connection(page):
    open_device(page, "Garden sensor")
    page.get_by_role("button", name="Find a good place").click()
    dialog = page.get_by_role("dialog")
    expect(dialog.get_by_label("Try a connection")).to_be_visible()
    page.locator("espnow2mqtt-panel").evaluate(
        "(panel) => panel._receivePlace({ asked: 1, answers: 1, can_try: false })"
    )
    expect(dialog).to_contain_text("To try a connection here, the bridge needs")
    expect(dialog.get_by_label("Try a connection")).to_have_count(0)


def test_the_page_checks_the_signal_as_often_as_you_choose(page):
    change = "data.devices.forEach((d) => Object.assign(d, { library, awake: true })); return data;"
    page.evaluate("window.library = '99.0.0'")
    panel = with_data(page, f"(data) => {{ {change} }}")
    panel.evaluate(
        """(panel) => {
            const { connection } = panel.hass;
            const subscribe = connection.subscribeMessage.bind(connection);
            panel.asked = [];
            connection.subscribeMessage = (tell, message) => {
                if (message.type.endsWith("find_place")) panel.asked.push([tell, message.per_second]);
                return subscribe(tell, message);
            };
        }"""
    )

    open_device(page, "Desk panel")
    page.get_by_role("button", name="Find a good place").click()
    dialog = page.get_by_role("dialog")
    choice = dialog.get_by_label("Check the signal")
    expect(choice).to_have_value("2")
    for speed, times in (("Once a second", 1), ("Four times a second", 4)):
        choice.select_option(speed)
        expect(choice).to_have_value(str(times))
        page.wait_for_function(
            "([panel, times]) => panel._dialog.perSecond === times",
            arg=[panel.element_handle(), times],
        )
    asked = panel.evaluate("(panel) => panel.asked.map(([tell, times]) => times)")
    assert asked == [2, 1, 4]
    # The first question can still get an answer, which the second one gets too
    late = """(panel) => {
        const { readings } = panel._dialog;
        panel.asked[0][0]({ heard: { rssi: -50 }, asked: 1, answers: 1, per_second: 2 });
        return panel._dialog.readings === readings;
    }"""
    assert panel.evaluate(late)

    # Four times needs a newer device, and a bridge that says that it can
    fast = choice.get_by_role("option", name="Four times a second")
    hint = "For four times a second, the bridge and the device need"
    expect(fast).to_be_enabled()
    expect(dialog).not_to_contain_text(hint)
    panel.evaluate("(panel) => { window.library = '0.47.0'; panel.again(); }")
    expect(fast).to_be_disabled()
    expect(dialog).to_contain_text(hint)
    panel.evaluate("(panel) => { window.library = '99.0.0'; panel.again(); }")
    expect(fast).to_be_enabled()
    older = "(panel) => panel._receivePlace({ asked: 1, answers: 1, per_second: 2 })"
    panel.evaluate(older)
    expect(fast).to_be_disabled()
    expect(dialog).to_contain_text(hint)

    panel.evaluate("(panel) => { window.library = '0.37.0'; panel.again(); }")
    expect(choice).to_be_disabled()
    expect(choice).to_have_value("1")
    expect(dialog).to_contain_text("To answer twice a second, the device needs")


def test_a_better_signal_sounds_higher(page):
    open_device(page, "Desk panel")
    page.evaluate(
        """() => {
            window.tones = [];
            const start = OscillatorNode.prototype.start;
            OscillatorNode.prototype.start = function (...when) {
                window.tones.push(this.frequency.value);
                return start.apply(this, when);
            };
        }"""
    )
    page.get_by_role("button", name="Find a good place").click()
    dialog = page.get_by_role("dialog")
    expect(dialog.locator(".reading")).to_be_visible()
    panel = page.locator("espnow2mqtt-panel")

    def hear(rssi):
        heard = {"rssi": rssi, "route": "Bridge", "relay": None}
        place = {"heard": heard, "asked": 10, "answers": 9, "per_second": 2}
        panel.evaluate("(panel, place) => panel._receivePlace(place)", place)
        page.wait_for_timeout(200)

    hear(-60)
    assert page.evaluate("tones") == []  # off until somebody turns it on
    sound = dialog.get_by_role("switch", name="Sound")
    expect(sound).not_to_be_checked()
    sound.click()
    panel.evaluate(
        """(panel) => panel._audio.state === "running"
            || new Promise((resolve) => (panel._audio.onstatechange = resolve))"""
    )
    for rssi in (-90, -70, -50):
        hear(rssi)
    weak, fair, good = page.evaluate("tones")
    assert weak < fair < good
    sound.click()
    hear(-50)
    assert len(page.evaluate("tones")) == 3
    sound.click()
    dialog.get_by_role("button", name="Done").click()
    assert panel.evaluate("(panel) => panel._audio === undefined")  # it ends with the dialog


def test_a_device_shows_which_one_it_is(page, home):
    open_device(page, "Hall button")
    expect(page.get_by_role("button", name="Edit")).to_be_visible()
    button = page.get_by_role("button", name="Show which one it is")
    expect(button).to_be_hidden()  # it has nothing for that
    page.go_back()

    open_device(page, "Desk panel")
    row = card(page, "Values and controls").get_by_role("button", name="Identify")
    expect(row).to_be_visible()
    button.click()
    expect(page.get_by_text("Desk panel shows itself now").first).to_be_visible()
    url = f"{home.url}/api/states/button.desk_panel_identify"
    pressed = home.session.get(url, timeout=60).json()["state"]
    assert pressed != "unknown"  # Home Assistant keeps the time of the press


def test_a_newer_device_leads_to_the_update_of_the_bridge(page, bridge, home):
    home.post("/api/states/update.bridge", json={"state": "on", "attributes": {}})
    with_data(page, "(data) => { data.bridges[0].update_entity = 'update.bridge'; return data; }")
    text = page.locator("espnow2mqtt-panel").evaluate(
        "(panel) => panel._refusal(panel._data.bridges[0], 'BadVersion')"
    )
    assert "Install the bridge's update" in text


def test_identical_devices_can_take_the_firmware_of_the_first_one(page):
    expect(card(page, "Devices")).not_to_contain_text("firmware")
    panel = with_data(
        page,
        """(data) => {
            const update = { product: "window", latest: "2", in_progress: false, percent: null, problem: "" };
            for (const d of data.devices) d.update = null;
            const named = (name) => data.devices.find((d) => d.name === name);
            named("Garden sensor").update = { ...update, installed: "2" };
            for (const name of ["Mailbox", "Hall button"]) named(name).update = { ...update, installed: "1" };
            return data;
        }""",
    )
    updates = card(page, "Same firmware as Garden sensor: install it on 2 more?")
    expect(updates).to_contain_text("Hall button, Mailbox.")
    rows = card(page, "Devices").get_by_role("listitem")
    hint = "Can take the new firmware of Garden sensor"
    expect(rows.filter(has_text=hint)).to_have_count(2)
    updates.get_by_role("button", name="Install all").click()
    calls = panel.evaluate("(panel) => panel.calls")
    names = panel.evaluate(
        "(panel) => panel.calls.map(([, { mac }]) => panel._data.devices.find((d) => d.mac === mac).name)"
    )
    assert ([kind for kind, _ in calls], names) == (["install"] * 2, ["Hall button", "Mailbox"])

    page.get_by_role("link", name="Mailbox").first.click()
    offer = card(page, "Same firmware as Garden sensor: install it here too?")
    expect(offer).to_contain_text("Garden sensor already has the new version, 2.")
    expect(offer.get_by_role("button", name="Install")).to_be_visible()


def test_the_channel_of_a_bridge_on_a_usb_cable(page):
    with_data(
        page,
        "(data) => { Object.assign(data.bridges[0], { port: '/dev/ttyUSB0', can_set_channel: true }); return data; }",
    )
    bridge_card = card(page, "ESP-NOW Bridge")
    expect(bridge_card).to_contain_text("USB")
    bridge_card.get_by_role("button", name="Settings").click()
    dialog = page.get_by_role("dialog")
    dialog.locator(".setting").filter(has_text="Wi-Fi channel").get_by_role("button").click()
    dialog.get_by_label("Channel").select_option("11")
    dialog.get_by_role("button", name="Save").click()
    expect(dialog).to_be_hidden()
    panel = page.locator("espnow2mqtt-panel")
    assert panel.evaluate("(panel) => panel.calls") == [
        ["suggest_channel", {"bridge": "bridge"}],
        ["set_channel", {"bridge": "bridge", "channel": 11}],
    ]


def test_channels_12_and_13_only_where_they_are_allowed(page):
    panel = with_data(
        page,
        """(data) => {
            Object.assign(data.bridges[0], { can_set_channel: true, more_channels: window.more });
            data.bridges[0].health.channel = window.current;
            return data;
        }""",
    )
    dialog = page.get_by_role("dialog")
    options = dialog.get_by_label("Channel").locator("option")
    for more, current, extra, hint in (
        ("allowed", 1, ["12", "13"], "are allowed in your country, but not in the US"),
        ("country", 1, [], "normally doesn't use them in your country"),
        ("no_country", 1, [], "first set your country under Settings > System > General"),
        ("old_bridge", 1, [], "install the bridge's update first"),
        # It can be there already, from a router
        ("country", 13, ["13"], "normally doesn't use them in your country"),
    ):
        panel.evaluate(
            """(panel, [more, current]) => {
                Object.assign(window, { more, current });
                panel.again();
                panel._close();
                panel._openChannel("bridge", current);
            }""",
            [more, current],
        )
        expect(dialog).to_contain_text(hint)
        expect(dialog.get_by_label("Channel")).to_have_value(str(current))
        expect(options).to_have_text(
            ["1", "6", "11", "2", "3", "4", "5", "7", "8", "9", "10", *extra]
        )
        groups = dialog.locator("optgroup")
        expect(groups).to_have_count(3 if extra else 2)
        if extra:
            expect(groups.last).to_have_attribute("label", "Not allowed everywhere")
            expect(groups.last.locator("option")).to_have_text(extra)


def test_it_suggests_a_channel(page):
    panel = with_data(
        page,
        "(data) => { Object.assign(data.bridges[0], { port: '/dev/ttyUSB0', can_set_channel: true }); return data; }",
    )
    panel.evaluate(
        """(panel) => {
            panel._call = (type, values) => {
                panel.calls.push([type, values]);
                return new Promise((resolve, reject) => Object.assign(panel, { resolve, reject }));
            };
        }"""
    )
    dialog = page.get_by_role("dialog")
    channel, advice = dialog.get_by_label("Channel"), dialog.get_by_role("status")

    def open_dialog():
        panel.evaluate("(panel) => { panel._close(); panel._openChannel('bridge', 1); }")
        expect(advice).to_contain_text("The bridge listens")

    def answer(best, reason, current=1):
        panel.evaluate(
            "(panel, answer) => panel.resolve(answer)",
            {
                "channel": best,
                "reason": reason,
                "current": current,
                "networks": {"1": 9, "6": 1, "11": 4},
            },
        )

    open_dialog()
    expect(channel).to_have_value("1")
    answer(6, "quietest")
    expect(advice).to_have_text("Channel 6 is the quietest one here.")
    expect(channel).to_have_value("6")
    expect(channel.locator("option")).to_have_text(
        [
            f"{number}{networks}"
            for number in (1, 6, 11, 2, 3, 4, 5, 7, 8, 9, 10)
            for networks in [
                {
                    1: " (9 networks nearby)",
                    6: " (1 network nearby)",
                    11: " (4 networks nearby)",
                }.get(number, "")
            ]
        ]
    )
    dialog.get_by_role("button", name="Save").click()
    assert panel.evaluate("(panel) => panel.calls.at(-1)") == [
        "set_channel",
        {"bridge": "bridge", "channel": 6},
    ]

    for reason, best, text in (
        (
            "silent",
            6,
            "No device reaches the bridge on channel 1. Of the others, 6 is the quietest.",
        ),
        ("lossy", 6, "Many packets get lost on channel 1. Of the others, 6 is the quietest."),
        ("works", 1, "Your devices get through well on channel 1, so stay on it."),
        ("quietest", 1, "Channel 1 is the quietest one here, so stay on it."),
        ("similar", 1, "No channel is much quieter than 1, so stay on it."),
    ):
        open_dialog()
        answer(best, reason)
        expect(advice).to_have_text(text)
        expect(channel).to_have_value(str(best))

    # Somebody has chosen one already
    open_dialog()
    channel.select_option("11")
    answer(6, "quietest")
    expect(advice).to_contain_text("Channel 6")
    expect(channel).to_have_value("11")

    # Without a suggestion, everything else works
    open_dialog()
    panel.evaluate(
        "(panel) => panel.reject(new Error('The bridge is waiting for a new device to pair'))"
    )
    expect(advice).to_have_text("No suggestion now. The bridge is waiting for a new device to pair")
    expect(channel).to_have_value("1")

    # The answer comes after the dialog is closed
    open_dialog()
    dialog.get_by_role("button", name="Cancel").click()
    answer(6, "quietest")
    expect(dialog).to_be_hidden()


def test_it_says_what_a_bridge_on_a_usb_cable_misses(page, bridge):
    bridge("offline")
    try:
        with_data(
            page,
            """(data) => {
                const usb = { port: "/dev/ttyUSB0", detail: "" };
                data.usb = [
                    { ...usb, mac: data.bridges[0].mac, title: "Known", state: "no_port", detail: "No such file" },
                    { ...usb, mac: "3485180d0e0f", title: "USB bridge 0d0e0f", state: "no_broker" },
                ];
                return data;
            }""",
        )
        known = card(page, "ESP-NOW Bridge")
        expect(known).to_contain_text("can't open its USB port. Check the cable. No such file")
        expect(known).not_to_contain_text("Check its power and Wi-Fi")
        expect(known.get_by_role("link", name="Change the port")).to_have_attribute(
            "href", "/config/integrations/integration/espnow2mqtt"
        )
        # MQTT has never seen this one
        expect(card(page, "USB bridge 0d0e0f")).to_contain_text(
            "can't connect it to your MQTT broker"
        )
        expect(card(page, "Known")).to_be_hidden()
    finally:
        bridge("online")


def test_a_new_bridge_takes_the_place_of_a_dead_one(page, bridge):
    bridge("offline")
    try:
        old = card(page, "ESP-NOW Bridge")
        panel = with_data(
            page,
            """(data) => {
                const [old] = data.bridges;
                if (!old.online) old.offline_since = "2026-01-01T00:00:00+00:00";
                const more = { name: "bridge_0d0e0f", mac: "3485180d0e0f", title: "New bridge" };
                data.bridges.push({ ...old, ...more, online: true, can_take_over: true, backup_state: "none" });
                return data;
            }""",
        )
        expect(old).to_contain_text(
            re.compile(r"New bridge is new and can take over its \d devices")
        )
        # It can't any more once it has a device
        page.get_by_role("button", name="Pair new device").click()
        dialog = page.get_by_role("dialog")
        expect(dialog).to_contain_text("Does this bridge replace ESP-NOW Bridge?")
        dialog.get_by_role("button", name="Pair anyway").click()
        expect(dialog.get_by_role("button", name="Start pairing")).to_be_visible()
        dialog.get_by_role("button", name="Cancel").click()
        page.get_by_role("button", name="Pair new device").click()
        dialog.get_by_role("button", name="Replace").click()
        expect(dialog).to_contain_text("New bridge gets its devices")
        dialog.get_by_role("button", name="Cancel").click()
        old.get_by_role("button", name="Replace").click()
        dialog = page.get_by_role("dialog")
        expect(dialog).to_contain_text("The old bridge must stay off")
        dialog.get_by_role("button", name="Replace").click()
        expect(dialog).to_contain_text("You don't have to pair them")
        assert panel.evaluate("(panel) => panel.calls") == [
            ["take_over", {"bridge": "bridge_0d0e0f", "old": "bridge"}]
        ]
        dialog.get_by_role("button", name="Done").click()
        # With a device, the new one can't take over
        panel = with_data(
            page,
            """(data) => {
                const [old] = data.bridges;
                if (!old.online) old.offline_since = "2026-01-01T00:00:00+00:00";
                const more = { name: "bridge_0d0e0f", mac: "3485180d0e0f", title: "New bridge" };
                data.bridges.push({ ...old, ...more, online: true, can_take_over: true });
                data.devices[0].bridge = "bridge_0d0e0f";
                return data;
            }""",
        )
        old.get_by_role("button", name="Replace").click()
        expect(dialog).to_contain_text("Remove that device here first")
        panel.evaluate(
            "(panel) => { panel._dialog = { kind: 'take-over', old: 'bridge', phase: 'started' }; }"
        )
        # The old name is online again, now with the new board
        bridge("online")
        expect(dialog).to_contain_text("You don't have to pair them")
        dialog.get_by_role("button", name="Done").click()
    finally:
        bridge("online")


def test_a_bridge_that_misses_only_mqtt_gets_the_login_again(page, bridge, home):
    home.post("/api/states/update.bridge", json={"state": "off", "attributes": {}})
    bridge("offline")
    try:
        bridge_card = card(page, "ESP-NOW Bridge")
        # It may still come back by itself
        with_data(
            page, "(data) => { data.bridges[0].update_entity = 'update.bridge'; return data; }"
        )
        expect(bridge_card).to_contain_text("may only be restarting")
        panel = with_data(
            page,
            """(data) => {
                data.bridges[0].update_entity = "update.bridge";
                data.bridges[0].since = data.bridges[0].offline_since = "2026-01-01T00:00:00+00:00";
                return data;
            }""",
        )
        expect(bridge_card).to_contain_text("The bridge can't connect to MQTT")
        bridge_card.get_by_role("button", name="Connect").click()
        dialog = page.get_by_role("dialog")
        # Nobody has entered a login for bridges since the update
        expect(dialog).to_contain_text("select Reconfigure")
        expect(dialog.get_by_role("button", name="Connect")).to_have_count(0)
        dialog.get_by_role("button", name="Close").click()
        with_data(
            page,
            """(data) => {
                data.bridges[0].update_entity = "update.bridge";
                data.bridges[0].since = data.bridges[0].offline_since = "2026-01-01T00:00:00+00:00";
                data.has_mqtt_login = true;
                return data;
            }""",
        )
        bridge_card.get_by_role("button", name="Connect").click()
        dialog.get_by_role("button", name="Connect").click()
        expect(dialog).to_contain_text("The login works")
        dialog.get_by_role("button", name="Done").click()
        assert panel.evaluate("(panel) => panel.calls") == [
            ["connect_bridge", {"bridge": "bridge"}]
        ]

        home.post("/api/states/update.bridge", json={"state": "unavailable"})
        expect(bridge_card).to_contain_text("Check its power and Wi-Fi")
    finally:
        bridge("online")


def test_it_says_when_home_assistant_finds_a_new_bridge(page):
    panel = page.locator("espnow2mqtt-panel")
    found = card(page, "New bridge on your network")

    def flow(ident: str, mac: str, **changes) -> dict:
        names = {"name": f"ESP-NOW Bridge {ident}"}
        context = {"source": "zeroconf", "unique_id": mac, "title_placeholders": names}
        flow = {"handler": "espnow2mqtt", "context": context, **changes}
        return {"type": "added", "flow_id": ident, "flow": flow}

    receive = "(panel, changes) => panel._receiveFlows(changes)"
    others = [flow("other", "a1:02:03:04:05:06", handler="hue"), flow("known", "b1:02:03:04:05:06")]
    panel.evaluate(receive, others)
    expect(card(page, "ESP-NOW Bridge")).to_be_visible()
    expect(found).to_be_hidden()
    panel.evaluate(receive, [flow("0d0e0f", "34:85:18:0d:0e:0f")])
    expect(found).to_contain_text("ESP-NOW Bridge 0d0e0f")
    expect(found.get_by_role("link", name="Add")).to_have_attribute(
        "href", "/config/integrations/dashboard"
    )
    panel.evaluate(receive, [{"type": "removed", "flow_id": "0d0e0f"}])
    expect(found).to_be_hidden()


def make_firmware(public_key: str, product: str = "desk_panel") -> dict:
    """A file with what the page looks for, as if it came from ESPHome."""
    facts = firmware.UPDATES.pack(
        firmware.LABEL, product.encode(), b"", public_key.encode(), int(time.time())
    )
    head = bytes([0xE9]) + bytes(11) + b"\x09" + bytes(19) + firmware.APP_MAGIC
    # More than Mosquitto keeps ready for a slow reader
    image = (head + bytes(300) + facts).ljust(1200 * firmware.BLOCK, b"\x5a")
    return {"name": f"{product}.ota.bin", "mimeType": "application/octet-stream", "buffer": image}


def test_a_firmware_from_a_file_is_signed_and_installed(page):
    open_device(page, "Desk panel")
    card(page, "Updates without a cable").get_by_role("button", name="Set up").click()
    dialog = page.get_by_role("dialog")
    expect(dialog).to_contain_text("Everybody who controls this Home Assistant")
    dialog.get_by_role("button", name="Make a key").click()
    lines = dialog.get_by_label("For the YAML").input_value()
    public_key = re.fullmatch(r'espnow2mqtt_device:\n  updates:\n    public_key: "(.{88})"', lines)[
        1
    ]
    with page.expect_download() as download:
        dialog.get_by_role("button", name="Save key").click()
    assert download.value.suggested_filename == "firmware-key.pem"
    saved = download.value.path().read_bytes()
    assert firmware.public_text(firmware.load_key(saved)) == public_key
    dialog.get_by_role("button", name="Close").click()
    # Later, the key is with the other settings
    page.locator("section.device").get_by_role("button", name="Settings").click()
    dialog.get_by_role("button", name="Show").click()
    expect(dialog.get_by_label("For the YAML")).to_have_value(lines)
    dialog.get_by_role("button", name="Close").click()

    files = card(page, "Install new firmware")
    choose = files.get_by_label("Firmware file")
    choose.set_input_files(make_firmware(public_key, "garden_sensor"))
    alert = files.get_by_role("alert")
    expect(alert).to_contain_text("is for garden_sensor, and this device takes desk_panel")
    expect(alert).to_contain_text("garden_sensor.ota.bin:")

    # As a file that comes from outside the browser
    file = make_firmware(public_key)
    data = page.evaluate_handle(
        """async ([name, size, head]) => {
            const bytes = new Uint8Array(size).fill(0x5a);
            bytes.set(Uint8Array.from(atob(head), (c) => c.charCodeAt(0)));
            const data = new DataTransfer();
            data.items.add(new File([bytes], name));
            return data;
        }""",
        [file["name"], len(file["buffer"]), base64.b64encode(file["buffer"][:600]).decode()],
    )
    # It is installed without another click, so nothing asks for one, not even for a moment
    page.locator("espnow2mqtt-panel").evaluate(
        """(panel) => {
            const root = panel.renderRoot;
            window.asked = 0;
            new MutationObserver(() => {
                window.asked += root.textContent.includes("Firmware to install");
            }).observe(root, { childList: true, subtree: true, characterData: true });
        }"""
    )
    files.dispatch_event("dragenter", {"dataTransfer": data})
    expect(files).to_have_class(re.compile("dragging"))
    files.dispatch_event("drop", {"dataTransfer": data})
    expect(page.get_by_role("heading", name="Installing build from")).to_be_visible(timeout=20_000)
    expect(files).to_be_hidden()
    expect(page.get_by_text("% sent. Keep the device powered")).to_be_visible()
    assert page.evaluate("() => window.asked") == 0
    # The last 20 seconds of the update are always the same, so nobody has to wait for them


def test_a_device_gets_firmware_from_esphome_with_one_button(page):
    panel = with_data(
        page,
        """(data) => {
            data.has_esphome = window.esphome ?? true;
            data.esphome_page = "http://192.0.2.10:6052";
            data.firmware_key = "key";
            const panel = data.devices.find((d) => d.name === "Desk panel");
            // The firmware of the test before may still be on its way
            const update = { ...panel.update, in_progress: false, problem: "", ...window.update };
            Object.assign(panel, { build: window.build ?? null, update });
            return data;
        }""",
    )

    def esphome_says(**build):
        state = {
            "file": "",
            "percent": None,
            "sending": False,
            "running": True,
            "error": "",
            **build,
        }
        panel.evaluate("(panel, build) => { window.build = build; panel.again(); }", state)

    open_device(page, "Desk panel")
    new = card(page, "Install new firmware")
    build = new.get_by_role("button", name="Install from ESPHome")
    choose = new.get_by_role("button", name="Choose file")
    build.click()
    assert [call[0] for call in panel.evaluate("(panel) => panel.calls")] == ["build"]

    # In the place where the installation shows up next
    building = card(page, "Building new firmware")
    failed = card(page, "Nothing was installed")
    expect(building).to_be_hidden()
    esphome_says()
    expect(building.get_by_role("status")).to_contain_text("Looking for the device in ESPHome")
    expect(build).to_be_disabled()
    expect(choose).to_be_disabled()
    esphome_says(file="desk-panel.yaml")
    expect(building.get_by_role("status")).to_contain_text("The first time takes several minutes")
    esphome_says(file="desk-panel.yaml", percent=40)
    expect(building.get_by_role("status")).to_contain_text(
        "ESPHome builds desk-panel.yaml: 40%. You can close"
    )
    expect(building.get_by_role("progressbar")).to_have_js_property("value", 40)
    esphome_says(file="desk-panel.yaml", percent=100, sending=True)
    expect(building.get_by_role("status")).to_contain_text("handing it to the bridge")
    # The bridge has it, and gets the word to send it. A person has to do that only if this fails.
    install = page.get_by_role("heading", name="Firmware to install: 9.0.0")
    panel.evaluate("(panel) => { window.update = { latest: '9.0.0' }; panel.again(); }")
    expect(building).to_be_visible()
    expect(install).to_be_hidden()
    esphome_says(
        file="desk-panel.yaml", running=False, error="ESPHome couldn't build desk-panel.yaml"
    )
    expect(failed.get_by_role("alert")).to_have_text("ESPHome couldn't build desk-panel.yaml.")
    expect(failed.get_by_role("link", name="Open in ESPHome")).to_have_attribute(
        "href", "http://192.0.2.10:6052/device/desk-panel.yaml"
    )
    expect(build).to_be_enabled()
    expect(building).to_be_hidden()
    expect(install).to_be_visible()
    panel.evaluate("(panel) => { window.update = {}; panel.again(); }")

    # What Home Assistant refuses at once
    panel.evaluate(
        """(panel) => {
            panel._call = async () => { throw new Error("The bridge is offline"); };
        }"""
    )
    panel.evaluate("(panel) => { window.build = null; panel.again(); }")
    build.click()
    expect(failed.get_by_role("alert")).to_have_text("The bridge is offline.")

    panel.evaluate("(panel) => { window.esphome = false; panel.again(); }")
    expect(build).to_be_hidden()
    settings = new.get_by_role("link", name="the ESP-NOW integration")
    expect(settings).to_have_attribute("href", "/config/integrations/integration/espnow2mqtt")


def test_the_progress_comes_into_view_on_a_phone(page):
    page.set_viewport_size({"width": 390, "height": 600})
    panel = with_data(
        page,
        """(data) => {
            data.has_esphome = true;
            data.firmware_key = "key";
            const panel = data.devices.find((d) => d.name === "Desk panel");
            const update = { ...panel.update, latest: panel.update.installed, in_progress: false };
            Object.assign(panel, { build: window.build ?? null, update, library: "0.1.0" });
            return data;
        }""",
    )

    def esphome_says(**build):
        state = {
            "file": "",
            "percent": None,
            "sending": False,
            "running": True,
            "error": "",
            **build,
        }
        panel.evaluate("(panel, build) => { window.build = build; panel.again(); }", state)

    open_device(page, "Desk panel")
    building = card(page, "Building new firmware")
    for name in ("Update", "Install from ESPHome"):
        panel.evaluate("(panel) => { window.build = null; panel.again(); }")
        page.get_by_role("button", name=name, exact=True).click()
        esphome_says()
        expect(building).to_be_in_viewport(ratio=1)
        # Only once. Then the person can look at something else.
        page.evaluate("() => window.scrollTo(0, document.body.scrollHeight)")
        expect(building).not_to_be_in_viewport()
        esphome_says(file="desk-panel.yaml", percent=40)
        expect(building).to_contain_text("40%")
        expect(building).not_to_be_in_viewport()


def test_it_says_what_has_changed_in_esphome(page):
    panel = with_data(
        page,
        """(data) => {
            data.has_esphome = true;
            data.esphome_page = window.esphome ?? "http://192.0.2.10:6052";
            data.esphome_problem = window.problem;
            data.firmware_key = "key";
            const panel = data.devices.find((d) => d.name === "Desk panel");
            // Without the firmware of the test before
            const update = { ...panel.update, latest: panel.update.installed, in_progress: false };
            const about = { build: null, update, changed_file: "desk-panel.yaml", ...window.about };
            Object.assign(panel, about);
            return data;
        }""",
    )

    def say(**about):
        panel.evaluate("(panel, about) => { window.about = about; panel.again(); }", about)

    say()
    row = device_row(page, "Desk panel")
    expect(row.locator(".new")).to_have_text("Update available")
    expect(device_row(page, "Mailbox")).not_to_contain_text("Update available")
    say(build={"file": "", "percent": 30, "sending": False, "running": True, "error": ""})
    expect(row.locator(".new")).to_have_text("Building its firmware: 30%")
    say()

    open_device(page, "Desk panel")
    new = card(page, "Install new firmware")
    expect(new).to_contain_text(
        "Changed in ESPHome. Your latest changes aren't on this device yet."
    )
    expect(new).not_to_contain_text("ESPHome builds the YAML of this device")
    install = new.get_by_role("button", name="Install from ESPHome")
    expect(install).to_have_class("primary")
    # One button brings a new version too
    say(library="0.1.0")
    expect(new).to_contain_text(re.compile(r"It also gets espnow2mqtt \d+\.\d+\.\d+\."))
    expect(page.get_by_role("button", name="Update", exact=True)).to_be_hidden()
    say(changed_file=None, up_to_date=True)
    expect(new).to_contain_text("Up to date with ESPHome.")
    panel.evaluate("(panel) => { window.problem = 'ESPHome asks for a password'; }")
    say(changed_file=None, up_to_date=False)
    expect(new).to_contain_text(
        "Can't see what has changed in ESPHome. ESPHome asks for a password."
    )
    panel.evaluate("(panel) => { window.problem = null; }")
    expect(new).not_to_contain_text("ESPHome builds")
    # Nothing to do, but it still works
    expect(install).not_to_have_class("primary")
    expect(install).to_be_enabled()
    # A build would bring this one
    say(changed_file=None, up_to_date=True, library="0.1.0")
    expect(new).not_to_contain_text("Up to date")
    say(changed_file=None)
    expect(new).not_to_contain_text("Up to date")
    expect(new).not_to_contain_text("Changed in ESPHome")
    expect(new).to_contain_text("ESPHome builds the YAML of this device")

    # One from Arduino, or one that has another name in ESPHome now
    say(changed_file=None, not_in_esphome=True, library="0.1.0")
    expect(new).to_contain_text("ESPHome has no device with the product desk_panel.")
    expect(new).to_contain_text("If you renamed it in ESPHome, set product to its old name there.")
    expect(install).to_be_enabled()
    expect(page.get_by_text("is out. This device works without it")).to_contain_text(
        "To update, build its firmware again and install it below."
    )
    expect(page.get_by_role("button", name="Update", exact=True)).to_be_hidden()

    # Its config
    expect(new).not_to_contain_text("Its config")
    say(esphome_file="devices/desk panel.yaml")
    expect(new).to_contain_text("Its config is devices/desk panel.yaml.")
    link = new.get_by_role("link", name="devices/desk panel.yaml")
    expect(link).to_have_attribute(
        "href", "http://192.0.2.10:6052/device/devices/desk%20panel.yaml"
    )
    expect(link).to_have_attribute("target", "_blank")
    panel.evaluate("(panel) => { window.esphome = '/app/esphome'; panel.again(); }")
    expect(link).to_have_attribute("href", "/app/esphome")
    expect(link).not_to_have_attribute("target", "_blank")


def test_the_values_go_before_firmware_that_nobody_needs(page):
    panel = with_data(
        page,
        """(data) => {
            data.has_esphome = window.esphome ?? true;
            data.firmware_key = "key";
            const panel = data.devices.find((d) => d.name === "Desk panel");
            const update = { ...panel.update, latest: panel.update.installed, in_progress: false };
            Object.assign(panel, { build: null, update, changed_file: null, ...window.about });
            return data;
        }""",
    )
    open_device(page, "Desk panel")
    titles = page.locator("section.card h2").filter(
        has_text=re.compile("^(Install new firmware|Values and controls)$")
    )
    first = ["Install new firmware", "Values and controls"]
    last = first[::-1]

    def say(**about):
        panel.evaluate("(panel, about) => { window.about = about; panel.again(); }", about)

    say(up_to_date=True)
    expect(titles).to_have_text(last)
    say(changed_file="desk-panel.yaml")
    expect(titles).to_have_text(first)
    # This has a button of its own
    say(library="0.1.0")
    expect(page.get_by_role("button", name="Update", exact=True)).to_be_visible()
    expect(titles).to_have_text(last)
    # And this needs the file here
    say(library="0.1.0", not_in_esphome=True)
    expect(titles).to_have_text(first)
    panel.evaluate("() => { window.esphome = false; }")
    say(library="0.1.0")
    expect(titles).to_have_text(first)
    say(changed_file="desk-panel.yaml")
    expect(titles).to_have_text(last)


def test_the_lines_for_a_new_device_get_the_key(page):
    panel = with_data(page, "(data) => { data.firmware_key = window.key ?? null; return data; }")
    page.get_by_role("button", name="Pair new device").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Prepare it in ESPHome").click()
    lines = dialog.get_by_label("For the YAML")
    expect(lines).to_have_value(re.compile(r"external_components:[^!]+\n\nespnow2mqtt_device:$"))
    # ESPHome's own assistant puts all four into a config
    expect(dialog).to_contain_text("remove wifi, api, ota and captive_portal")
    address = dialog.get_by_role("link", name="enter the address of your ESPHome")
    expect(address).to_have_attribute("href", re.compile("/updates#esphome-address$"))
    converter = dialog.get_by_role("link", name="the website does that for you")
    expect(converter).to_have_attribute("href", re.compile("/convert$"))
    dialog.get_by_role("button", name="Make a key").click()
    assert panel.evaluate("(panel) => panel.calls.at(-1)[0]") == "create_firmware_key"
    panel.evaluate("(panel) => { window.key = 'BNX6+/='; panel.again(); }")
    expect(lines).to_have_value(
        re.compile('espnow2mqtt_device:\n  updates:\n    public_key: "BNX6\\+/="$')
    )
    expect(converter).to_have_attribute("href", re.compile("/convert#key=BNX6%2B%2F%3D$"))
    expect(dialog).to_contain_text("Later updates need no cable")
    dialog.get_by_role("button", name="Copy lines").click()
    dialog.get_by_role("button", name="Back").click()
    expect(dialog.get_by_role("button", name="Start pairing")).to_be_visible()


def test_a_new_device_starts_in_esphome(page):
    panel = with_data(
        page,
        """(data) => {
            data.has_esphome = true;
            data.esphome_page = "http://192.0.2.10:6052";
            data.firmware_key = window.key ?? null;
            return data;
        }""",
    )
    panel.evaluate(
        """(panel) => {
            const call = panel._call.bind(panel);
            panel._call = async (type, message) => {
                await call(type, message);
                if (type === "create_in_esphome") {
                    if (message.name === "Porch") throw new Error("ESPHome already has it");
                    return { file: "garden-sensor.yaml" };
                }
            };
        }"""
    )
    page.get_by_role("button", name="Pair new device").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Create it in ESPHome").click()
    create = dialog.get_by_role("button", name="Create", exact=True)
    expect(create).to_be_disabled()
    dialog.get_by_label("Name").fill("Porch")
    dialog.get_by_label("Chip").select_option("ESP32-C3")

    # What is typed stays
    dialog.get_by_role("button", name="Make a key").click()
    assert panel.evaluate("(panel) => panel.calls.at(-1)[0]") == "create_firmware_key"
    panel.evaluate("(panel) => { window.key = 'BNX6'; panel.again(); }")
    expect(dialog.get_by_role("button", name="Make a key")).to_have_count(0)
    expect(dialog.get_by_label("Name")).to_have_value("Porch")
    create.click()
    expect(dialog.get_by_role("alert")).to_have_text("ESPHome already has it")
    dialog.get_by_label("Chip").select_option("ESP8266")
    expect(dialog).to_contain_text("An ESP8266 gets new versions over USB")
    dialog.get_by_label("Chip").select_option("ESP32-C3")
    dialog.get_by_label("Name").fill("Garden sensor")
    dialog.get_by_label("Name").press("Enter")

    expect(dialog.get_by_role("heading")).to_have_text("garden-sensor.yaml is in ESPHome")
    expect(dialog).to_contain_text("add your own parts")
    expect(dialog).to_contain_text("Plug into this computer")
    assert panel.evaluate("(panel) => panel.calls.at(-1)") == [
        "create_in_esphome", {"name": "Garden sensor", "chip": "esp32c3"},
    ]  # fmt: skip
    link = dialog.get_by_role("link", name="Open ESPHome")
    expect(link).to_have_attribute("href", "http://192.0.2.10:6052/device/garden-sensor.yaml")
    expect(link).to_have_attribute("target", "_blank")
    assert link.evaluate("(a) => getComputedStyle(a).color !== getComputedStyle(a).backgroundColor")
    dialog.get_by_role("button", name="Pair it").click()
    expect(dialog.get_by_role("button", name="Start pairing")).to_be_visible()

    # The lines for a config that is there already
    dialog.get_by_role("button", name="Create it in ESPHome").click()
    dialog.get_by_role("button", name="Get the lines for its YAML").click()
    expect(dialog.get_by_label("For the YAML")).to_have_value(re.compile("BNX6"))
    expect(dialog).not_to_contain_text("enter the address of your ESPHome")


def test_a_new_device_can_start_from_an_example(page):
    panel = with_data(
        page, "(data) => ({ ...data, has_esphome: true, esphome_page: '/app/esphome' })"
    )
    panel.evaluate(
        """(panel) => {
            const call = panel._call.bind(panel);
            panel._call = async (type, message) => {
                await call(type, message);
                if (type === "create_in_esphome") return { file: "hall-door.yaml" };
            };
        }"""
    )
    page.get_by_role("button", name="Pair new device").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Create it in ESPHome").click()
    what = dialog.get_by_label("What it is")
    offered = what.evaluate("(select) => [...select.options].map((o) => o.value).filter(Boolean)")
    source = (ROOT / "custom_components/espnow2mqtt/starter.py").read_text()
    known = re.search(r"EXAMPLES: Final = \((.*?)\n\)", source, re.S)[1]
    assert sorted(offered) == sorted(re.findall(r'"([a-z-]+)"', known))
    assert all((ROOT / f"examples/esphome/{example}.yaml").is_file() for example in offered)

    dialog.get_by_label("Name").fill("Hall door")
    what.select_option("A door or a window")
    # The examples don't fit every chip
    dialog.get_by_label("Chip").select_option("ESP32-S31")
    expect(what).to_have_count(0)
    dialog.get_by_label("Chip").select_option("ESP8266")
    expect(what).to_have_count(0)
    dialog.get_by_role("button", name="Create", exact=True).click()
    expect(dialog).to_contain_text("add your own parts")
    created = "(panel) => panel.calls.filter(([type]) => type === 'create_in_esphome').at(-1)[1]"
    assert panel.evaluate(created) == {"name": "Hall door", "chip": "esp8266"}

    dialog.get_by_role("button", name="Pair it").click()
    dialog.get_by_role("button", name="Create it in ESPHome").click()
    dialog.get_by_label("Name").fill("Hall door")
    what.select_option("A door or a window")
    dialog.get_by_role("button", name="Create", exact=True).click()
    expect(dialog).to_contain_text("The first lines say what you need")
    assert panel.evaluate(created) == {"name": "Hall door", "chip": "esp32", "example": "battery"}


def test_the_options_open_from_the_integration(page):
    page.goto(page.url.split("/espnow2mqtt")[0] + "/config/integrations/integration/espnow2mqtt")
    page.get_by_role("button", name="Configure").click()
    expect(page.get_by_text("Show problems under Repairs")).to_be_visible()
    expect(page.get_by_text("Only if you run ESPHome yourself")).to_be_visible()


def test_all_older_devices_get_firmware_from_esphome(page):
    panel = with_data(
        page,
        """(data) => {
            data.device_version = data.bridges[0].health.version = "0.99.0";
            data.has_esphome = window.esphome ?? true;
            data.firmware_key = "key";
            for (const device of data.devices) {
                device.build = window.builds?.[device.name] ?? null;
                device.library = "0.99.0";
                device.update = null;
            }
            const update = { product: "x", installed: "1", latest: "1", in_progress: false };
            for (const name of ["Desk panel", "Mailbox"]) {
                Object.assign(data.devices.find((d) => d.name === name), { library: "0.12.0", update });
            }
            const garden = data.devices.find((d) => d.name === "Garden sensor");
            garden.library = (window.cable ?? true) ? "0.12.0" : "0.99.0";
            Object.assign(data.devices.find((d) => d.name === "Desk panel"), window.desk);
            return data;
        }""",
    )

    def say(**window):
        panel.evaluate("(panel, w) => { Object.assign(window, w); panel.again(); }", window)

    devices = card(page, "Devices")
    expect(devices).to_contain_text("3 devices can get espnow2mqtt 0.99.0")
    devices.get_by_role("button", name="Update them").click()
    dialog = page.get_by_role("dialog")
    expect(dialog.get_by_role("listitem")).to_have_text(["Desk panel", "Mailbox"])
    expect(dialog).to_contain_text("You can update these only over USB: Garden sensor.")
    dialog.get_by_role("button", name="Install from ESPHome").click()
    expect(dialog).to_be_hidden()
    calls = panel.evaluate("(panel) => panel.calls")
    assert [call[0] for call in calls] == ["build", "build"]
    assert len({call[1]["mac"] for call in calls}) == 2
    # So ESPHome gets the newest code first
    assert [call[1]["version"] for call in calls] == ["0.99.0"] * 2

    build = {"file": "x.yaml", "percent": 30, "sending": False, "running": True, "error": ""}
    say(builds={"Desk panel": build, "Mailbox": {**build, "percent": None}})
    expect(device_row(page, "Desk panel")).to_contain_text("Building its firmware: 30%")
    expect(device_row(page, "Mailbox")).to_contain_text("Waiting for its new firmware")
    expect(devices.get_by_role("button", name="Update them")).to_be_disabled()
    say(builds={"Desk panel": {**build, "running": False, "error": "No"}})
    expect(device_row(page, "Desk panel")).to_contain_text("Its update failed")
    expect(devices.get_by_role("button", name="Update them")).to_be_enabled()

    # One that can't start leaves the dialog open
    panel.evaluate("(panel) => { panel._call = async () => { throw new Error('No key'); }; }")
    devices.get_by_role("button", name="Update them").click()
    dialog.get_by_role("button", name="Install from ESPHome").click()
    expect(dialog.get_by_role("alert")).to_contain_text("No key")
    dialog.get_by_role("button", name="Cancel").click()

    say(esphome=False)
    expect(devices).to_contain_text("3 devices can get espnow2mqtt 0.99.0")
    expect(devices.get_by_role("button", name="Update them")).to_be_hidden()
    expect(devices.get_by_role("link", name="Show how")).to_be_visible()

    # The same on the page of one device
    say(esphome=True, builds={})
    expect(devices.get_by_role("link", name="Show how")).to_be_visible()  # one needs a cable
    say(cable=False)
    expect(devices).to_contain_text("2 devices can get espnow2mqtt 0.99.0")
    expect(devices.get_by_role("link", name="What's new")).to_have_attribute(
        "href", re.compile("/changelog$")
    )
    expect(devices.get_by_role("link", name="Show how")).to_be_hidden()
    panel.evaluate(
        "(panel) => { panel.calls = []; panel._call = async (type, values) => void panel.calls.push([type, values]); }"
    )
    open_device(page, "Desk panel")
    hint = page.get_by_text("espnow2mqtt 0.99.0 is out")
    expect(hint).not_to_contain_text("build its firmware again")
    expect(hint.get_by_role("link", name="What's new")).to_have_attribute(
        "href", re.compile("/changelog$")
    )
    update = page.get_by_role("button", name="Update", exact=True)
    update.click()
    install = page.get_by_role("button", name="Install from ESPHome")
    install.click()  # the YAML as it is, unless it has changes
    say(desk={"changed_file": "x.yaml"})
    expect(page.get_by_text("Your latest changes aren't on this device yet")).to_be_visible()
    install.click()
    calls = panel.evaluate("(panel) => panel.calls.splice(1).concat(panel.calls)")
    assert [(name, about.get("version")) for name, about in calls] == [
        ("build", None), ("build", "0.99.0"), ("build", "0.99.0"),
    ]  # fmt: skip
    say(builds={"Desk panel": build}, desk={"changed_file": None})
    expect(update).to_be_disabled()
    # An ESP8266 can't go back, so the page asks first
    say(builds={}, desk={"model": "ESP8266"})
    update.click()
    expect(dialog.get_by_role("heading")).to_have_text("Install new firmware on Desk panel?")
    dialog.get_by_role("button", name="Cancel").click()
    assert len(panel.evaluate("(panel) => panel.calls")) == 1
    say(esphome=False)
    expect(update).to_be_hidden()
    expect(hint).to_contain_text("build its firmware again and install it below")


def test_devices_that_changed_in_esphome_get_their_firmware_from_the_list(page):
    panel = with_data(
        page,
        """(data) => {
            data.device_version = data.bridges[0].health.version = "0.99.0";
            data.has_esphome = window.esphome ?? true;
            data.firmware_key = "key";
            const update = { product: "x", installed: "1", latest: "1", in_progress: false };
            for (const device of data.devices) {
                Object.assign(device, { build: null, library: "0.99.0", update: null, changed_file: null, not_in_esphome: false });
                Object.assign(device, window.about?.[device.name] && { update, ...window.about[device.name] });
            }
            return data;
        }""",
    )

    def say(**window):
        panel.evaluate("(panel, w) => { Object.assign(window, w); panel.again(); }", window)

    devices = card(page, "Devices")
    line = devices.locator(".version")
    dialog = page.get_by_role("dialog")
    expect(line).to_be_hidden()
    changed = {"changed_file": "a.yaml"}
    say(about={"Desk panel": changed})
    expect(line.locator("p")).to_have_text("Desk panel was changed in ESPHome.")
    line.get_by_role("button", name="Update it").click()
    expect(dialog.get_by_role("heading")).to_have_text("Update Desk panel")
    expect(dialog.get_by_role("listitem")).to_have_text(["Desk panel"])
    dialog.get_by_role("button", name="Install from ESPHome").click()
    expect(dialog).to_be_hidden()
    assert [call[0] for call in panel.evaluate("(panel) => panel.calls")] == ["build"]

    # An ESP8266 gets its warning here too
    say(about={"Desk panel": changed, "Mailbox": {**changed, "model": "ESP8266"}})
    expect(line.locator("p")).to_have_text("2 devices were changed in ESPHome.")
    line.get_by_role("button", name="Update them").click()
    expect(dialog.get_by_role("alert")).to_contain_text("This is about Mailbox.")
    dialog.get_by_role("button", name="Cancel").click()

    # ESPHome can't build this one
    arduino = {"library": "0.12.0", "not_in_esphome": True}
    say(about={"Desk panel": arduino})
    expect(line.locator("p")).to_contain_text("Desk panel can get espnow2mqtt 0.99.0.")
    expect(line.get_by_role("link", name="Show how")).to_be_visible()
    expect(line.get_by_role("button")).to_be_hidden()
    say(about={"Desk panel": arduino, "Mailbox": changed})
    line.get_by_role("button", name="Update them").click()
    expect(dialog.get_by_role("listitem")).to_have_text(["Mailbox"])
    expect(dialog).to_contain_text("ESPHome doesn't have these")
    expect(dialog).to_contain_text("choose the file on their pages: Desk panel.")
    dialog.get_by_role("button", name="Cancel").click()

    # One line and one button for both reasons
    old = {"library": "0.12.0"}
    say(about={"Desk panel": changed, "Mailbox": old, "Garden sensor": {**changed, **old}})
    expect(line.locator("p")).to_contain_text(
        "3 devices can get your changes from ESPHome and espnow2mqtt 0.99.0. What's new"
    )
    line.get_by_role("button", name="Update them").click()
    expect(dialog.get_by_role("listitem").filter(has_text=":")).to_have_text(
        [
            "Desk panel: your changes",
            "Garden sensor: your changes and espnow2mqtt 0.99.0",
            "Mailbox: espnow2mqtt 0.99.0",
        ]
    )
    dialog.get_by_role("button", name="Cancel").click()

    # Its firmware is there already, so there is a button for that
    ready = {"product": "x", "installed": "1", "latest": "2", "in_progress": False}
    say(about={"Desk panel": {**changed, "update": ready}})
    expect(line).to_be_hidden()


def test_the_activity_says_how_long_a_download_took(page):
    with_data(
        page,
        """(data) => {
            const { mac, name } = data.devices.find((d) => d.name === "Desk panel");
            const about = { type: "updated", mac, name, time: new Date().toISOString() };
            data.activity = [
                { ...about, detail: "1.3.0", seconds: null },
                { ...about, detail: "1.4.0", seconds: 120 },
                { ...about, detail: "1.5.0", seconds: 118 },
                { ...about, detail: "1.5.1", seconds: 389, storing: 3, waiting: 0, lost: 1023 },
                { ...about, detail: "1.6.0", seconds: 41, storing: 26, waiting: 3, lost: 14 },
                {
                    ...about, detail: "1.7.0", seconds: 13, storing: 2, waiting: 0, lost: 5, size: 975000,
                    long_fast: 480, long: 0, fast: 6, normal: 12, again: 4, relayed: 18, mbit_11: 960, mbit_5: 0, mbit_1: 90,
                    unconfirmed: 3, packet_us: 1940,
                },
            ];
            return data;
        }""",
    )
    entries = card(page, "Recent activity").get_by_role("listitem")
    expect(entries.first).to_contain_text("Desk panel now runs 1.7.0")
    expect(entries.first).to_contain_text("The download took 13 seconds, 75 KB/s.")
    expect(entries.first).to_contain_text(
        "Answers from the bridge: 480 long and fast, 6 fast, 12 normal, and 4 of them again. 18 answers went through a relay. "
        "Packets: 960 at 11 Mbit/s, 90 at 1 Mbit/s, 3 not confirmed, 1.9 ms each."
    )
    expect(entries.nth(1)).to_contain_text("Desk panel now runs 1.6.0")
    expect(entries.nth(1)).to_contain_text(
        "The device spent 26 s on its flash, and it waited 3 s for data. Packets got lost 14 times."
    )
    expect(entries.nth(2)).to_contain_text("Packets got lost more than 1000 times.")
    for number, took in enumerate(["41 seconds.", "6 min 29 s.", "1 min 58 s.", "2 min."], 1):
        expect(entries.nth(number)).to_contain_text(f"The download took {took}")
    expect(entries.last).not_to_contain_text("The download took")


def test_a_key_from_the_command_line(page):
    pem = firmware.make_key()
    open_device(page, "Mailbox")
    card(page, "Updates without a cable").get_by_role("button", name="Set up").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name=re.compile("I have a key|Change key")).click()
    text = dialog.get_by_label("Or paste its text")
    text.fill("hello")
    dialog.get_by_role("button", name="Use this key").click()
    expect(dialog.get_by_role("alert")).to_contain_text("This is not a key for firmware")
    dialog.get_by_label("Choose the file").set_input_files(
        {"name": "firmware-key.pem", "mimeType": "application/x-pem-file", "buffer": pem}
    )
    expect(text).to_have_value(pem.decode())
    dialog.get_by_role("button", name="Use this key").click()
    public_key = firmware.public_text(firmware.load_key(pem))
    expect(dialog.get_by_label("For the YAML")).to_have_value(re.compile(re.escape(public_key)))


ESP8266 = """(data) => {
    const update = { product: "x", installed: "1", latest: "1", in_progress: false, percent: null, problem: "" };
    data.firmware_key = "key";
    data.has_esphome = window.esphome ?? false;
    for (const name of ["Mailbox", "Garden sensor", "Desk panel"]) {
        const model = name === "Desk panel" ? "ESP32-S3" : "ESP8266";
        const now = window.updates === undefined ? update : window.updates && { ...update, ...window.updates };
        Object.assign(data.devices.find((d) => d.name === name), { model, update: now, build: null });
    }
    // They come in the order in which Home Assistant heard of them
    data.devices.sort((a, b) => (a.name < b.name ? 1 : -1));
    return data;
}"""


def test_the_setup_for_an_esp8266_warns_and_has_one_more_line(page):
    page.evaluate("window.updates = null")
    with_data(page, ESP8266)
    open_device(page, "Mailbox")
    setup = card(page, "Updates without a cable")
    expect(setup).to_contain_text("On an ESP8266, this is risky")
    more = setup.get_by_role("link", name="More about it")
    expect(more).to_have_attribute("href", re.compile("/updates#esp8266$"))
    setup.get_by_role("button", name="Set up").click()
    dialog = page.get_by_role("dialog")
    expect(dialog.get_by_role("alert")).to_contain_text("can't go back to its old firmware")
    expect(dialog).to_contain_text("stays dead until you connect it to a computer over USB")
    expect(dialog).to_contain_text("Press RST on the board")
    expect(dialog.get_by_label("For the YAML")).to_have_value(
        'espnow2mqtt_device:\n  updates:\n    public_key: "key"\n    accept_risk: true'
    )
    dialog.get_by_role("button", name="Close").click()

    page.get_by_role("button", name="Back").click()
    open_device(page, "Desk panel")
    setup = card(page, "Updates without a cable")
    expect(setup).not_to_contain_text("risky")
    expect(more).to_have_attribute("href", re.compile("/updates#set-it-up-once$"))
    setup.get_by_role("button", name="Set up").click()
    expect(dialog.get_by_role("alert")).to_be_hidden()
    expect(dialog).not_to_contain_text("Press RST")
    expect(dialog.get_by_label("For the YAML")).not_to_have_value(re.compile("accept_risk"))


def test_every_install_on_an_esp8266_asks_first(page):
    page.evaluate("window.esphome = true")
    panel = with_data(page, ESP8266)
    dialog = page.get_by_role("dialog")
    sure = dialog.get_by_role("button", name="Install anyway")

    def calls():
        return panel.evaluate("(panel) => panel.calls.splice(0).map(([type]) => type)")

    def say(**window):
        panel.evaluate("(panel, w) => { Object.assign(window, w); panel.again(); }", window)

    # From ESPHome
    open_device(page, "Mailbox")
    new = card(page, "Install new firmware")
    expect(new).to_contain_text("An ESP8266 can't go back to its old firmware")
    new.get_by_role("button", name="Install from ESPHome").click()
    expect(dialog.get_by_role("heading")).to_have_text("Install new firmware on Mailbox?")
    expect(dialog).to_contain_text("the new firmware crashes or can't reach the bridge")
    expect(dialog).to_contain_text("the power fails while it installs the firmware")
    dialog.get_by_role("button", name="Cancel").click()
    assert calls() == []
    new.get_by_role("button", name="Install from ESPHome").click()
    sure.click()
    expect(dialog).to_be_hidden()
    assert calls() == ["build"]

    # From a file
    say(esphome=False)
    expect(new).to_contain_text("Standard format")
    panel.evaluate(
        "(panel) => { panel._sendFirmware = (d, file) => panel.calls.push([file.name]); }"
    )
    file = {"name": "mailbox.bin", "mimeType": "application/octet-stream", "buffer": b"x"}
    new.get_by_label("Firmware file").set_input_files(file)
    expect(sure).to_be_visible()
    assert calls() == []
    sure.click()
    assert calls() == ["mailbox.bin"]

    # One that is on the MQTT server
    say(updates={"latest": "2"})
    page.get_by_role("button", name="Install", exact=True).click()
    assert calls() == []
    sure.click()
    assert calls() == ["install"]

    # An ESP32 goes back by itself
    page.get_by_role("button", name="Back").click()
    open_device(page, "Desk panel")
    expect(card(page, "Install new firmware")).not_to_contain_text("ESP8266")
    page.get_by_role("button", name="Install", exact=True).click()
    expect(dialog).to_be_hidden()
    assert calls() == ["install"]

    # All at once
    page.get_by_role("button", name="Back").click()
    page.get_by_role("button", name="Install all").click()
    expect(dialog.get_by_role("heading")).to_have_text("Install new firmware on 3 devices?")
    expect(dialog.get_by_role("alert")).to_contain_text("This is about Garden sensor, Mailbox.")
    sure.click()
    assert calls() == ["install"] * 3


def test_it_says_if_an_esp8266_does_not_come_back(page):
    page.evaluate("window.updates = { latest: '2', in_progress: true, percent: 100 }")
    # In what the page gets, so that it stays when Home Assistant sends something new
    silent = f"""(data) => {{
        const changed = ({ESP8266})(data);
        const device = changed.devices.find((d) => d.name === "Mailbox");
        const minutes = window.silentMinutes ?? 0;
        device.last_seen = new Date(Date.now() - minutes * 60000).toISOString();
        return changed;
    }}"""
    panel = with_data(page, silent)
    open_device(page, "Mailbox")
    running = card(page, "Installing 2")
    expect(running).to_contain_text("Don't turn its power off")
    page.evaluate("window.silentMinutes = 5")
    panel.evaluate("(panel) => panel.again()")
    expect(running).to_contain_text("install firmware over USB")


def test_a_new_board_takes_the_place_of_a_broken_one(page):
    panel = with_data(
        page,
        """(data) => {
            const old = data.devices.find((d) => d.name === "Garden sensor");
            const twin = { ...old, mac: "a90203040506", device_id: null };
            data.devices = data.devices.filter((d) => !window.gone || d !== old);
            if (window.more) data.devices.push({ ...twin, mac: "a90203040507", name: "Attic" });
            return { ...data, devices: [...data.devices, twin] };
        }""",
    )
    panel.evaluate(
        """(panel) => {
            const call = panel._call.bind(panel);
            panel._call = async (type, message) => {
                await call(type, message);
                if (type === "replacement") {
                    if (message.by !== "a90203040506") throw new Error("Not this one");
                    return {
                        name: "Garden sensor", kept: ["sensor.garden_sensor_temperature"],
                        gone: ["Status"], users: ["Too hot"],
                    };
                }
                if (type === "replace_device") {
                    window.gone = true;
                    panel.again();
                }
            };
        }"""
    )
    device_row(page, "Garden sensor").first.click()
    page.locator("section.device").get_by_role("button", name="Settings").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Replace").click()
    expect(dialog.get_by_role("heading")).to_have_text("Replace Garden sensor")
    # The one with the same name is chosen already
    choice, replace = (
        dialog.get_by_label("New device"),
        dialog.get_by_role("button", name="Replace"),
    )
    expect(choice).to_have_value("a90203040506")
    expect(choice.locator("option:checked")).to_have_text("Garden sensor (A9:02:03:04:05:06)")
    expect(dialog).to_contain_text("One entity takes over the old ID")
    expect(dialog).to_contain_text("they go away: Status.")
    choice.select_option(label="Hall button")
    expect(dialog.get_by_role("alert")).to_have_text("Not this one")
    expect(dialog).not_to_contain_text("One entity")
    expect(replace).to_be_disabled()
    choice.select_option("a90203040506")
    # The list still shows what it is about if another device comes
    panel.evaluate("(panel) => { window.more = true; panel.again(); }")
    expect(choice.get_by_role("option", name="Attic")).to_be_attached()
    expect(choice).to_have_value("a90203040506")
    replace.click()
    expect(dialog.get_by_role("heading")).to_have_text("The old device is replaced")
    expect(dialog.get_by_role("listitem")).to_have_text("Too hot")
    call, values = panel.evaluate("(panel) => panel.calls.at(-1)")
    assert call == "replace_device" and values["by"] == "a90203040506" != values["mac"]
    dialog.get_by_role("button", name="Done").click()
    assert page.url.endswith("/device/a90203040506")


def two_bridges(page: Page):
    """Two bridges that can move a device. A test changes window.at, .device, .garage and .links."""
    panel = with_data(
        page,
        """(data) => {
            const garage = { name: "garage", mac: "3485180d0e0f", title: "Garage", links: [], online: true };
            data.bridges[0].health.moves = true;
            data.bridges[0].links = window.links ?? [];
            const { health } = data.bridges[0];
            const own = { ...garage, health: { ...health, devices: 0 }, ...window.garage };
            data.bridges.push({ ...data.bridges[0], ...own });
            const device = data.devices.find((d) => d.name === "Garden sensor");
            Object.assign(device, { bridge: window.at ?? "bridge", awake: false }, window.device);
            data.devices.find((d) => d.name === "Desk panel").awake = true;
            return data;
        }""",
    )

    def shows(**known):
        panel.evaluate("(panel, known) => { Object.assign(window, known); panel.again(); }", known)

    return panel, shows


def open_move(page: Page):
    page.locator("section.device").get_by_role("button", name="Settings").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Move").click()
    return dialog


def test_a_device_moves_to_another_bridge(page):
    device_row(page, "Garden sensor").click()
    page.locator("section.device").get_by_role("button", name="Settings").click()
    dialog = page.get_by_role("dialog")
    expect(dialog.get_by_role("button", name="Replace")).to_be_visible()
    # There is no other bridge
    expect(dialog.get_by_role("button", name="Move")).to_have_count(0)
    dialog.get_by_role("button", name="Close").click()

    panel, shows = two_bridges(page)
    dialog = open_move(page)
    expect(dialog.get_by_role("heading")).to_have_text("Move Garden sensor")
    expect(dialog.get_by_label("New bridge").get_by_role("option")).to_have_text(["Garage"])
    expect(dialog).to_contain_text("it uses the new bridge after it next wakes")
    expect(dialog).to_contain_text("it goes back by itself")
    dialog.get_by_role("button", name="Move").click()
    call = ["move_device", {"mac": "a10203040501", "bridge": "garage"}]
    expect(dialog.get_by_role("heading")).not_to_have_text("Move Garden sensor")
    assert panel.evaluate("(panel) => panel.calls") == [call]

    shows(at="garage", device={"route": None, "rssi": None, "relay": None, "relays": None})
    title, status = dialog.get_by_role("heading"), dialog.get_by_role("status")
    expect(title).to_have_text("Garden sensor moved to Garage")
    expect(status).to_contain_text("The device sleeps, and uses Garage after it next wakes")
    shows(device={"route": None, "rssi": None, "relay": None, "awake": True})
    expect(status).to_contain_text("Garage waits for its first report")
    shows(device={"route": "Bridge", "rssi": -64, "relay": None, "relays": 0, "awake": True})
    expect(status).to_have_text("Garage hears it. The signal is good, -64 dBm.")
    shows(at="bridge")
    expect(title).to_have_text("Garden sensor is back at ESP-NOW Bridge")
    expect(status).to_contain_text("It didn't reach Garage")
    dialog.get_by_role("button", name="Done").click()
    expect(dialog).to_have_count(0)


def test_it_says_what_a_move_changes_and_why_it_can_not_be(page):
    device_row(page, "Desk panel").first.click()
    panel, shows = two_bridges(page)
    # The sensor goes through it, and controls its LED, as its own button does
    desk, garden = "a10203040504", "a10203040501"
    row = {"trigger": "x", "when": "press", "target": desk, "control": "led", "command": "ON"}
    links = [{**row, "source": source, "works": True} for source in (garden, desk)]
    shows(device={"relay": desk, "relays": 1}, links=links)
    dialog = open_move(page)
    expect(dialog).to_contain_text("1 device reaches ESP-NOW Bridge through it")
    expect(dialog).to_contain_text("Its direct control with Garden sensor stops until both")
    expect(dialog).not_to_contain_text("after it next wakes")  # it is always on

    move, hints = dialog.get_by_role("button", name="Move"), dialog.locator(".hint")
    for garage, option, hint in (
        ({"online": False}, "Garage (offline)", "Garage is offline."),
        (
            {"health": {"version": "0.20.0"}},
            "Garage (needs its update)",
            "Install its update first.",
        ),
        (
            {"health": {"moves": True, "devices": 20, "max_devices": 20}},
            "Garage (full)",
            "Garage has no room for another device.",
        ),
        (
            {"backup_state": "unreadable"},
            "Garage (needs its backup key)",
            "Enter the key of that backup on its page first.",
        ),
    ):
        shows(garage=garage)
        expect(dialog.get_by_role("option")).to_have_text(option)
        expect(hints).to_contain_text(hint)
        expect(move).to_be_disabled()
    shows(garage={})
    expect(move).to_be_enabled()

    panel.evaluate(
        "(panel) => { panel._call = async () => { throw new Error('No room there'); }; }"
    )
    move.click()
    expect(dialog.get_by_role("alert")).to_have_text("No room there")
    expect(move).to_be_enabled()


def test_pairing_offers_the_place_of_one_that_went_silent(page, bridge):
    dialog = start_pairing(page)
    with_data(
        page,
        """(data) => {
            const old = { ...data.devices[0], mac: "a90203040506", name: "Window contact" };
            data.devices.push({ ...old, device_id: null, quiet: window.quiet ?? false });
            return data;
        }""",
    )
    bridge("pair")
    expect(dialog).to_contain_text("Window contact is paired")
    offer = dialog.get_by_role("button", name="take its place")
    expect(offer).to_have_count(0)
    page.locator("espnow2mqtt-panel").evaluate("(panel) => { window.quiet = true; panel.again(); }")
    offer.click()
    expect(dialog.get_by_role("heading")).to_have_text("Replace Window contact")
    expect(dialog.get_by_label("New device")).not_to_have_value("")
    dialog.get_by_role("button", name="Cancel").click()


def test_the_settings_of_a_bridge_fit_on_a_phone(page):
    page.set_viewport_size({"width": 340, "height": 700})
    with_data(
        page,
        """(data) => {
            const led = { can_set: true, pin: null }, antenna = { can_set: true, low: [], high: [] };
            Object.assign(data.bridges[0], { led, antenna, can_use_cable: true, can_set_channel: true });
            return Object.assign(data, { has_backup_key: true });
        }""",
    )
    bridge_card = card(page, "ESP-NOW Bridge")
    bridge_card.get_by_role("button", name="Settings").click()
    dialog = page.get_by_role("dialog")
    settings = dialog.locator(".setting")
    expect(settings).to_have_count(6)
    for button in settings.get_by_role("button").all():
        height = "(button) => button.clientHeight"
        assert button.evaluate(height) < 45  # one line
    dialog.get_by_role("button", name="Close").click()
    expect(dialog).to_be_hidden()
    # The pencil is only for the name and the area
    bridge_card.get_by_role("button", name="Edit").click()
    expect(dialog.get_by_label("Name")).to_have_value("ESP-NOW Bridge")
    expect(settings).to_have_count(0)
    expect(dialog.get_by_role("button", name="Save")).to_be_in_viewport()


def test_a_bridge_without_settings_has_no_button_for_them(page):
    with_data(
        page,
        "(data) => Object.assign(data, { devices: [], has_backup_key: false })",
    )
    bridge_card = card(page, "ESP-NOW Bridge")
    expect(bridge_card.get_by_role("button", name="Edit")).to_be_visible()
    expect(bridge_card.get_by_role("button", name="Settings")).to_be_hidden()


def test_the_top_of_a_device_fits_on_a_phone(page):
    page.set_viewport_size({"width": 340, "height": 700})
    open_device(page, "Desk panel")
    top = page.locator("section.device")
    height = "(text) => text.clientHeight / parseFloat(getComputedStyle(text).lineHeight)"
    for text in (top.get_by_role("heading"), top.locator(".status")):
        assert text.evaluate(height) < 1.5  # one line
    expect(top.get_by_role("button", name="Forget device")).to_be_visible()


def test_a_page_starts_at_its_top_and_the_list_where_it_was(page):
    page.set_viewport_size({"width": 340, "height": 400})
    row = device_row(page, "Garden sensor")
    row.scroll_into_view_if_needed()
    at = page.evaluate("window.scrollY")
    assert at > 0
    row.click()
    expect(page.get_by_role("heading", name="Garden sensor", level=1)).to_be_visible()
    page.wait_for_function("window.scrollY === 0")
    page.mouse.wheel(0, 200)
    page.wait_for_function("window.scrollY > 0")
    page.go_back()
    expect(row).to_be_visible()
    # The text in its rows changes with the time
    page.wait_for_function("(at) => Math.abs(window.scrollY - at) < 30", arg=at)


def test_a_device_can_replace_the_one_that_it_was_on_wifi(page):
    device_row(page, "Garden sensor").click()
    expect(page.get_by_text("Values and controls")).to_be_visible()
    expect(page.get_by_text("This device was on Wi-Fi before")).to_have_count(0)
    panel = with_data(
        page,
        """(data) => {
            data.devices.find((d) => d.name === "Garden sensor").before = window.gone ? null : {
                waits: Boolean(window.waits),
                name: "Garden",
                kept: ["sensor.garden_temperature", "sensor.garden_humidity"],
                gone: ["WiFi Signal", "Status"],
                users: ["Too hot"],
            };
            return data;
        }""",
    )
    offer = card(page, "This device was on Wi-Fi before")
    expect(offer).to_contain_text("Home Assistant still has Garden under ESPHome")
    offer.get_by_role("button", name="Replace the old one").click()
    dialog = page.get_by_role("dialog")
    expect(dialog.get_by_role("heading")).to_have_text("Replace the old Garden?")
    expect(dialog).to_contain_text("2 entities take over the old IDs")
    expect(dialog.get_by_role("listitem").first).to_have_text("sensor.garden_temperature")
    expect(dialog).to_contain_text("they go away: WiFi Signal, Status.")
    expect(dialog).to_contain_text("Then you delete the old device under ESPHome")
    dialog.get_by_role("button", name="Replace").click()
    # Only the user removes what ESPHome's integration has
    expect(dialog.get_by_role("heading")).to_have_text("Now delete the old Garden")
    expect(dialog.get_by_role("link", name="ESPHome")).to_have_attribute(
        "href", "/config/integrations/integration/esphome"
    )
    expect(dialog.get_by_role("listitem")).to_have_text("Too hot")
    ((call, values),) = panel.evaluate("(panel) => panel.calls")
    assert call == "keep_entities" and len(values["mac"]) == 12
    panel.evaluate("(panel) => { window.waits = true; panel.again(); }")
    dialog.get_by_role("button", name="Done").click()
    expect(offer).to_have_count(0)
    waiting = card(page, "Now delete the old Garden")
    expect(waiting).to_contain_text("takes over its entity IDs and its history as soon as")
    expect(waiting.get_by_role("link", name="ESPHome")).to_be_visible()
    # It is gone from ESPHome
    panel.evaluate("(panel) => { window.gone = true; panel.again(); }")
    expect(waiting).to_have_count(0)
