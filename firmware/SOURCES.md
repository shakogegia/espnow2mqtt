# Source code of the ready-made firmware

The ready-made firmware (`espnow2mqtt-*.bin`) contains code from several projects. As a whole it is under the [GNU General Public License 3.0](https://github.com/esphome/esphome/blob/dev/LICENSE), because ESPHome's C++ code is. You may use, share and change it under that license, and it comes without any warranty.

| Part | License | Source code |
|---|---|---|
| This project | Apache-2.0 | The release's tag, or its **Source code** download |
| ESPHome | GPL-3.0 | `esphome-*.tar.gz` in the same release |
| ESP-IDF, with FreeRTOS, lwIP, mbedTLS and others | Apache-2.0, and [others](https://docs.espressif.com/projects/esp-idf/en/stable/COPYRIGHT.html) | [espressif/esp-idf](https://github.com/espressif/esp-idf). ESPHome's `esp32` component names the version |
| Espressif's Wi-Fi and radio libraries | Apache-2.0 | None. Espressif publishes them only in compiled form: [esp32-wifi-lib](https://github.com/espressif/esp32-wifi-lib), [esp-phy-lib](https://github.com/espressif/esp-phy-lib), [esp-coex-lib](https://github.com/espressif/esp-coex-lib) |

The test device and the sensor for the ESP8266 have these instead of the ones from Espressif above:

| Part | License | Source code |
|---|---|---|
| Arduino core for the ESP8266, with lwIP and BearSSL | LGPL-2.1, BSD and MIT | [esp8266/Arduino](https://github.com/esp8266/Arduino). ESPHome's `esp8266` component names the version |
| Espressif's NonOS SDK, with the Wi-Fi and radio libraries | [Espressif MIT](https://github.com/espressif/ESP8266_NONOS_SDK/blob/master/LICENSE) | None for the libraries. Espressif publishes them only in compiled form: [ESP8266_NONOS_SDK](https://github.com/espressif/ESP8266_NONOS_SDK) |

Every firmware for an ESP32 with Wi-Fi contains those compiled libraries, ESPHome's own included.

## Build it yourself

Get the source code of the release and run this in it. It downloads ESPHome, ESP-IDF and the compilers, and builds the same firmware. `tools/firmware.py --matrix` lists the builds.

```
make esphome
tools/firmware.py build bridge-esp32s3 out
```

You can install your own build on your board over USB. Nothing in the firmware or the board stops you.
