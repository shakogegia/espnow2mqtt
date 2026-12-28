"""What the page "Convert an existing ESPHome config" of the website gives people. Compiles nothing.

The tests in docs/test check that its results are these files. Run it with ESPHome's Python: `make test-yaml`.
"""

from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import unittest

from esphome import loader
from esphome.core import CORE

from test_device_yaml import GITHUB, ROOT, esphome

CONFIGS = ROOT / "docs/test/configs"
PARTS = json.loads((ROOT / "docs/.vitepress/theme/networkParts.json").read_text())

SECRETS = "\n".join(
    f"{name}: {value}"
    for name, value in {
        "wifi_ssid": "Home",
        "wifi_password": "correct horse",
        "ap_password": "battery staple",
        "ota_password": "abc",
        "mqtt_user": "a",
        "mqtt_password": "b",
        "api_key": "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=",
    }.items()
)

# The page leaves something in these that only a person can decide
UNFINISHED = {"doorbell"}


class WebsiteConfigs(unittest.TestCase):
    def test_esphome_accepts_both(self):
        def run(path: Path) -> tuple[int, str, str]:
            files = {
                "secrets.yaml": SECRETS,
                "my_components/nothing/__init__.py": "CONFIG_SCHEMA = {}\n",
            }
            files |= {other.name: other.read_text() for other in path.parent.glob("common*.yaml")}
            text = path.read_text().replace(GITHUB, str(ROOT / "components"))
            return esphome(["compile", "--only-generate"], text, files)

        paths = [
            folder / name
            for folder in sorted(CONFIGS.iterdir())
            for name in ("before.yaml", "after.yaml")
        ]
        with ThreadPoolExecutor() as pool:
            results = dict(zip(paths, pool.map(run, paths)))
        for path, (code, output, generated) in results.items():
            name = path.parent.name
            with self.subTest(config=name, file=path.name):
                if path.name == "after.yaml" and name in UNFINISHED:
                    self.assertNotEqual(code, 0)
                    continue
                self.assertEqual(code, 0, output)
                self.assertEqual("Espnow2MqttDevice" in generated, path.name == "after.yaml")

    def test_the_page_knows_everything_that_needs_a_network(self):
        CORE.data = {
            "core": {"target_platform": "esp32", "target_framework": "esp-idf"},
            "esp32": {"variant": "ESP32"},
        }
        CORE.raw_config = {}
        CORE.config = {}
        folder = Path(loader.__file__).parent / "components"
        names = sorted(path.parent.name for path in folder.glob("*/__init__.py"))
        needs = {name: set(loader.get_component(name).dependencies) for name in names}
        for domain in names:
            if not loader.get_component(domain).is_platform_component:
                continue
            for name in names:
                if (folder / name / domain).exists() or (folder / name / f"{domain}.py").exists():
                    if platform := loader.get_platform(domain, name):
                        needs[f"{domain}.{name}"] = set(platform.dependencies)
        found = {"wifi", "network", "ethernet"}
        while more := {
            name for name, needed in needs.items() if name not in found and needed & found
        }:
            found |= more
        self.assertGreater(len(found), 50)
        unknown = [name for name in found if name not in PARTS and name.split(".")[0] not in PARTS]
        self.assertEqual(sorted(unknown), [], "add these to networkParts.json")


if __name__ == "__main__":
    unittest.main()
