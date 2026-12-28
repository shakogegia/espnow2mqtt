"""Starts what the page needs: a broker, tools/simulate_bridge.py, Home Assistant and a browser."""

from contextlib import contextmanager
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import time

from playwright.sync_api import Page, expect, sync_playwright
import pytest
import requests

ROOT = Path(__file__).parents[2]
# Debian and Ubuntu have it outside of a user's PATH
SEARCH_PATH = os.environ["PATH"] + os.pathsep + "/usr/sbin"

expect.set_options(timeout=10_000)

# What the two devices of tools/simulate_bridge.py that sleep for long say, which the broker doesn't keep
NOT_KEPT = {"sensor.garden_sensor_battery": "9", "sensor.bedroom_climate_battery": "78"}


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait_until(ready, what: str, seconds: float = 60):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if result := ready():
            return result
        time.sleep(0.1)
    raise TimeoutError(f"{what} took more than {seconds} seconds")


@contextmanager
def running(command: list, log: Path, **options):
    """Run a program until the end of the block. Its output is in the message if it fails."""
    with log.open("w") as output:
        process = subprocess.Popen(
            [str(part) for part in command], stdout=output, stderr=subprocess.STDOUT, **options
        )

    def check(ready):
        def ready_or_dead():
            assert process.poll() is None, f"{command[0]} ended:\n{log.read_text()}"
            return ready()

        return ready_or_dead

    process.check = check
    try:
        yield process
    finally:
        process.terminate()
        try:
            process.wait(20)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


@pytest.fixture(scope="session")
def broker(tmp_path_factory) -> int:
    """An MQTT broker. Returns its port."""
    program = shutil.which("mosquitto", path=SEARCH_PATH)
    assert program, "The page's tests need mosquitto. On Debian and Ubuntu: apt install mosquitto"
    folder, port = tmp_path_factory.mktemp("broker"), free_port()
    config = folder / "mosquitto.conf"
    config.write_text(f"listener {port} 127.0.0.1\nallow_anonymous true\npersistence false\n")

    def answers():
        with socket.socket() as s:
            return s.connect_ex(("127.0.0.1", port)) == 0

    with running([program, "-c", config], folder / "log") as process:
        wait_until(process.check(answers), "mosquitto")
        yield port


@pytest.fixture(scope="session")
def bridge(broker, tmp_path_factory):
    """Types a command into the simulated bridge. It pairs a device only when told to."""
    command = [
        sys.executable, ROOT / "tools/simulate_bridge.py",
        "--host", "127.0.0.1", "--port", broker, "--pair-after", "1000",
    ]  # fmt: skip
    log = tmp_path_factory.mktemp("bridge") / "log"
    with running(command, log, stdin=subprocess.PIPE, text=True) as process:

        def say(line: str) -> None:
            process.stdin.write(f"{line}\n")
            process.stdin.flush()

        yield say


class HomeAssistant:
    """Home Assistant's HTTP API, after the steps that a user takes in the browser."""

    def __init__(self, url: str) -> None:
        self.url = url
        self.session = requests.Session()
        self.session.trust_env = False  # no proxy to this computer
        self.tokens: dict = {}

    def answers(self) -> bool:
        try:
            return self.session.get(f"{self.url}/api/onboarding", timeout=5).ok
        except requests.ConnectionError:
            return False

    def post(self, path: str, **options):
        response = self.session.post(f"{self.url}{path}", timeout=60, **options)
        assert response.ok, f"{path}: {response.status_code} {response.text}"
        return response.json()

    def state(self, entity: str) -> str | None:
        response = self.session.get(f"{self.url}/api/states/{entity}", timeout=60)
        return response.json()["state"] if response.ok else None

    def onboard(self) -> None:
        client = {"client_id": f"{self.url}/"}
        user = {"name": "Test", "username": "test", "password": "test-password", "language": "en"}
        code = self.post("/api/onboarding/users", json={**client, **user})["auth_code"]
        login = {**client, "grant_type": "authorization_code", "code": code}
        self.tokens = self.post("/auth/token", data=login)
        self.session.headers["Authorization"] = f"Bearer {self.tokens['access_token']}"
        for step in ("core_config", "analytics"):
            self.post(f"/api/onboarding/{step}")
        self.post("/api/onboarding/integration", json={**client, "redirect_uri": f"{self.url}/"})

    def add_integration(self, domain: str, answers: dict) -> None:
        flows = "/api/config/config_entries/flow"
        step = self.post(flows, json={"handler": domain})
        step = self.post(f"{flows}/{step['flow_id']}", json=answers)
        assert step["type"] == "create_entry", step

    def set_options(self, domain: str, answers: dict) -> None:
        entries = self.session.get(f"{self.url}/api/config/config_entries/entry", timeout=60).json()
        (entry,) = (e["entry_id"] for e in entries if e["domain"] == domain)
        flows = "/api/config/config_entries/options/flow"
        step = self.post(flows, json={"handler": entry})
        step = self.post(f"{flows}/{step['flow_id']}", json=answers)
        assert step["type"] == "create_entry", step

    def save_automation(self, key: str, config: dict | None) -> None:
        """Save an automation as the editor does, or delete it."""
        path = f"{self.url}/api/config/automation/config/{key}"
        method = "DELETE" if config is None else "POST"
        response = self.session.request(method, path, json=config, timeout=60)
        assert response.ok, f"{path}: {response.status_code} {response.text}"

    def browser_state(self) -> dict:
        """What the frontend keeps in the browser after a login."""
        tokens = {
            **self.tokens,
            "hassUrl": self.url,
            "clientId": f"{self.url}/",
            "expires": int((time.time() + self.tokens["expires_in"]) * 1000),
        }
        stored = [{"name": "hassTokens", "value": json.dumps(tokens)}]
        return {"cookies": [], "origins": [{"origin": self.url, "localStorage": stored}]}


@pytest.fixture(scope="session")
def home(broker, bridge, tmp_path_factory) -> HomeAssistant:
    """Home Assistant with the integration and the devices of the simulated bridge."""
    folder, port = tmp_path_factory.mktemp("home"), free_port()
    (folder / "custom_components").symlink_to(ROOT / "custom_components")
    (folder / "configuration.yaml").write_text(
        "frontend:\nautomation: !include automations.yaml\n"
    )
    (folder / "automations.yaml").write_text("[]\n")
    home = HomeAssistant(f"http://127.0.0.1:{port}")
    command = [sys.executable, "-m", "homeassistant", "--config", folder]
    # Not the port in the YAML, because Home Assistant then opens a dialog about it
    environment = {**os.environ, "SETUP_PORT": str(port)}
    with running(command, folder / "log", env=environment) as process:
        wait_until(process.check(home.answers), "Home Assistant")
        home.onboard()
        other = {"set_client_cert": False, "set_ca_cert": "off"}
        home.add_integration(
            "mqtt", {"broker": "127.0.0.1", "port": broker, "other_settings": other}
        )
        home.add_integration("espnow2mqtt", {})
        # The broker keeps neither the signals nor the values of a device that sleeps for long, and
        # Home Assistant drops what arrives while it still adds the entities. So the bridge says
        # them until they have arrived, or the first tests would depend on how fast this was.

        def has_values() -> bool:
            bridge("report")
            time.sleep(0.5)
            return all(home.state(entity) == value for entity, value in NOT_KEPT.items())

        wait_until(has_values, "The values of the devices")
        yield home


@pytest.fixture(scope="session")
def browser():
    """The browser in E2M_BROWSER, or else the Chrome of this computer."""
    path = os.environ.get("E2M_BROWSER") or None
    with sync_playwright() as playwright:
        browser = playwright.chromium.launch(
            executable_path=path, channel=None if path else "chrome"
        )
        yield browser
        browser.close()


@pytest.fixture
def page(home, browser) -> Page:
    """The ESP-NOW page in a new tab. An error in its script fails the test."""
    context = browser.new_context(
        base_url=home.url, storage_state=home.browser_state(), locale="en-US"
    )
    context.set_default_timeout(10_000)
    page = context.new_page()
    errors = []
    page.on("pageerror", lambda error: errors.append(f"{error}\n{error.stack}"))
    page.goto("/espnow2mqtt")
    expect(page.get_by_role("heading", name="ESP-NOW", exact=True)).to_be_visible(timeout=30_000)
    yield page
    context.close()
    # Home Assistant's own scripts miss the integrations that this setup leaves out
    assert not [error for error in errors if "espnow2mqtt" in error]


@pytest.fixture
def lamps(page, bridge):
    """Adds four lamps when the test calls this. They are gone again before the next test."""
    panel = page.locator("espnow2mqtt-panel")

    def wait_for(number: int) -> None:
        count = "(panel) => panel._data?.devices.filter((d) => d.name.startsWith('Lamp ')).length"
        wait_until(lambda: panel.evaluate(count) == number, f"{number} lamps")

    def come() -> None:
        bridge("more")
        wait_for(4)

    yield come
    bridge("fewer")
    wait_for(0)
