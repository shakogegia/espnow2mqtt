# Source code of the bridge firmware

The ready-made bridge firmware (`espnow2mqtt-bridge-*.bin`) contains code from several projects. As a whole it is under the [GNU General Public License 3.0](https://github.com/esphome/esphome/blob/dev/LICENSE), because ESPHome's C++ code is. You may use, share and change it under that license, and it comes without any warranty.

| Part | License | Source code |
|---|---|---|
| This project | Apache-2.0 | The release's tag, or its **Source code** download |
| ESPHome | GPL-3.0 | `esphome-*.tar.gz` in the same release |
| ESP-IDF, with FreeRTOS, lwIP, mbedTLS and others | Apache-2.0, and [others](https://docs.espressif.com/projects/esp-idf/en/stable/COPYRIGHT.html) | [espressif/esp-idf](https://github.com/espressif/esp-idf). ESPHome's `esp32` component names the version |
| Espressif's Wi-Fi and radio libraries | Apache-2.0 | None. Espressif publishes them only in compiled form: [esp32-wifi-lib](https://github.com/espressif/esp32-wifi-lib), [esp-phy-lib](https://github.com/espressif/esp-phy-lib), [esp-coex-lib](https://github.com/espressif/esp-coex-lib) |

Every firmware for an ESP32 with Wi-Fi contains those compiled libraries, ESPHome's own included.

## Build it yourself

Get the source code of the release and run this in it. It downloads ESPHome, ESP-IDF and the compilers, and builds the same firmware. `tools/bridge_firmware.py --matrix` lists the builds.

```
make esphome
tools/bridge_firmware.py build esp32s3 out
```

You can install your own build on your bridge over USB. Nothing in the firmware or the bridge stops you.
