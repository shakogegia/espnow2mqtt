#!/usr/bin/env python3
"""Puts the device library together as PlatformIO and the Arduino IDE want it.

  tools/package_library.py <folder>

Writes <folder>/espnow2mqtt with the library, the license, a readme and the Arduino
examples, and packs it as espnow2mqtt-<version>.zip for the Arduino IDE. In the
repo, the examples and the license are outside of lib/.
"""

from pathlib import Path
import re
import shutil
import sys

from version import ROOT, check

README = """# espnow2mqtt

Battery-powered ESP32 and ESP8266 devices in Home Assistant, over ESP-NOW and MQTT. This library
is for the devices. They also need an espnow2mqtt bridge, which is an ESP32 with
ESPHome.

- [Website](https://shakogegia.github.io/espnow2mqtt/)
- [Make a device](https://shakogegia.github.io/espnow2mqtt/devices)
- [Source code and issues](https://github.com/shakogegia/espnow2mqtt)

Nothing has run on real hardware yet. Licensed under the Apache License 2.0.
"""


def package(out: Path) -> Path:
    version = check()
    library = out / "espnow2mqtt"
    if library.exists():
        sys.exit(f"{library} already exists")
    shutil.copytree(ROOT / "lib/espnow2mqtt", library)
    shutil.copy(ROOT / "LICENSE", library)
    (library / "README.md").write_text(README)

    for sketch in sorted((ROOT / "examples").glob("*/src/main.cpp")):
        name = sketch.parent.parent.name
        folder = library / "examples" / name
        folder.mkdir(parents=True)
        # The Arduino IDE finds the library by the header at its top level.
        text = re.sub(
            r'#include "espnow2mqtt/esp\d*_device\.h"', "#include <e2m.h>", sketch.read_text()
        )
        (folder / f"{name}.ino").write_text(text)

    return Path(
        shutil.make_archive(str(out / f"espnow2mqtt-{version}"), "zip", out, "espnow2mqtt")
    )


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    print(package(Path(sys.argv[1])))
