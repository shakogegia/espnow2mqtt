"""Takes the pictures of the ESP-NOW page for the README and the docs: make pictures"""

from io import BytesIO
from pathlib import Path

from PIL import Image, ImageDraw
from playwright.sync_api import Page, expect
import pytest

FOLDER = Path(__file__).parents[2] / "docs/images"
SCALE = 2
MARGIN = 14
BORDERS = {"light": "#d5d9de", "dark": "#3a3f45"}


@pytest.fixture
def page(home, browser) -> Page:
    context = browser.new_context(
        base_url=home.url,
        storage_state=home.browser_state(),
        locale="en-US",
        device_scale_factor=SCALE,
    )
    page = context.new_page()
    page.goto("/espnow2mqtt")
    expect(page.get_by_role("heading", name="ESP-NOW", exact=True)).to_be_visible(timeout=30_000)
    yield page
    context.close()


def save(page: Page, name: str, clip: dict, radius: int = 12) -> None:
    """Save this part of the page, light and dark, with a thin border and round corners."""
    for theme, border in BORDERS.items():
        page.emulate_media(color_scheme=theme)
        page.wait_for_timeout(700)  # the colors fade
        image = Image.open(BytesIO(page.screenshot(clip=clip))).convert("RGB")
        box = (0, 0, image.width - 1, image.height - 1)
        ImageDraw.Draw(image).rounded_rectangle(box, radius * SCALE, outline=border, width=SCALE)
        # Four times larger, so that the corners are smooth
        mask = Image.new("L", (image.width * 4, image.height * 4))
        box = (0, 0, mask.width - 1, mask.height - 1)
        ImageDraw.Draw(mask).rounded_rectangle(box, radius * 4 * SCALE, fill=255)
        image.putalpha(mask.resize(image.size, Image.Resampling.LANCZOS))
        image.save(FOLDER / f"{name}-{theme}.webp", quality=88, method=6)


def around(page: Page, target) -> dict:
    page.mouse.move(0, 0)  # so that nothing is highlighted
    page.wait_for_timeout(700)  # until nothing moves
    return target.bounding_box()


def card(page: Page, title: str):
    return page.locator("section").filter(has=page.get_by_role("heading", name=title, exact=True))


def test_pictures(page, bridge):
    # The size of a small window, so that the text is still easy to read in the docs
    page.set_viewport_size({"width": 1000, "height": 1200})
    bridge("report")
    expect(card(page, "Devices")).to_contain_text("via Desk panel")

    requests = card(page, "Waiting for your permission")
    expect(requests.get_by_role("listitem")).to_have_count(2)
    save(page, "page-permission", around(page, requests))
    for name in ("light.desk", "sun.sun"):
        question = requests.get_by_role("listitem").filter(has_text=name)
        question.get_by_role("button", name="Allow", exact=True).click()
        expect(question).to_be_hidden()

    page.get_by_role("button", name="Pair new device").click()
    dialog = page.get_by_role("dialog")
    dialog.get_by_role("button", name="Start pairing").click()
    expect(dialog).to_contain_text("Looking for a device")
    save(page, "page-pairing", around(page, dialog), radius=28)
    dialog.get_by_role("button", name="Stop").click()
    expect(dialog).to_be_hidden()

    devices = card(page, "Devices")
    devices.get_by_role("button", name="Connections").click()
    expect(devices).to_contain_text("Through Desk panel")
    save(page, "page-connections", around(page, devices))
    devices.get_by_role("button", name="List").click()

    # Up to the end of the devices. The button to pair one is below, where it hides no device.
    end = around(page, devices)
    height = int(end["y"] + end["height"] + MARGIN)
    save(page, "page", {"x": 0, "y": 0, "width": 1000, "height": height})

    # A walk with the garden sensor, to where the relay hears it well
    page.get_by_role("link", name="Garden sensor").last.click()
    page.get_by_role("button", name="Find a good place").click()
    expect(dialog.get_by_label("Try a connection")).to_be_visible()
    expect(dialog.locator(".reading")).to_be_visible()
    page.locator("espnow2mqtt-panel").evaluate(
        """(panel, walk) => {
            panel._stopAsking();
            const heard = panel._dialog.readings.at(-1);
            panel._dialog = { ...panel._dialog, readings: [] };
            for (const relay_rssi of walk) {
                panel._receivePlace({ heard: { ...heard, relay_rssi }, asked: 0, answers: 0, can_try: true });
            }
        }""",
        [-79, -77, -78, -74, -71, -72, -67, -64, -65, -60, -58, -59, -56, -55],
    )
    save(page, "page-place", around(page, dialog), radius=28)
    dialog.get_by_role("button", name="Done").click()
    page.go_back()

    page.get_by_role("link", name="Desk panel").first.click()
    expect(page.get_by_role("heading", name="Desk panel", level=1)).to_be_visible()
    save(page, "page-device", around(page, card(page, "Values and controls")))

    # What a button and two sensors do to its LED without Home Assistant
    links = card(page, "Direct control")
    add = links.get_by_role("button", name="Add")
    then = dialog.get_by_role("group", name="And then")
    add.click()
    dialog.get_by_label("When this happens").select_option("Button: press")
    dialog.get_by_role("button", name="Add").click()
    expect(links.get_by_role("listitem")).to_have_count(1)
    add.click()
    dialog.get_by_label("When this happens").select_option("Lid: open")
    only_if = dialog.get_by_role("group", name="Only if")
    only_if.get_by_role("button", name="It is dark").click()
    then.get_by_role("button", name="Turn off again").click()
    dialog.get_by_label("After that ends").select_option("5 min")
    dialog.get_by_role("button", name="Add").click()
    expect(links.get_by_role("listitem")).to_have_count(2)
    add.click()
    dialog.get_by_label("When this happens").select_option("Soil moisture goes below")
    dialog.get_by_label("Below (%)").fill("30")
    dialog.get_by_label("Below (%)").press("Tab")
    dialog.get_by_label("After that").select_option("10 min")
    dialog.get_by_role("heading").click()  # so that no field has the focus
    save(page, "page-direct-control-dialog", around(page, dialog), radius=28)
    dialog.get_by_role("button", name="Add").click()
    expect(links.get_by_role("listitem")).to_have_count(3)
    # The bridge says what it did with the first one, in the row and in a message that goes
    first = links.get_by_role("listitem").first
    first.get_by_role("button", name="Try it now").click()
    expect(first).to_contain_text("Ran just now")
    expect(page.get_by_text("The bridge did this now.")).to_have_count(0, timeout=15_000)
    save(page, "page-direct-control", around(page, links))

    # The dialog has heard a button, and four lamps can blink
    page.get_by_role("button", name="Back").click()
    bridge("more")
    expect(card(page, "Devices")).to_contain_text("Lamp 3")
    page.wait_for_timeout(1500)  # until the lamps have said how they are
    links.get_by_role("button", name="Add").click()
    bridge("change moisture 36")
    page.wait_for_timeout(1000)
    bridge("press")
    heard = dialog.get_by_role("group", name="Press the button now").get_by_role("listitem")
    expect(heard.first).to_contain_text("3 seconds ago")
    dialog.get_by_role("heading").click()
    save(page, "page-direct-control-find", around(page, dialog), radius=28)
