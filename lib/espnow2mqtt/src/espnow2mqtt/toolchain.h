#pragma once

// The headers without others include this one, so it comes before anything that an old
// compiler doesn't know.

#ifdef ARDUINO_ARCH_ESP32
#include <esp_arduino_version.h>
#if ESP_ARDUINO_VERSION_MAJOR < 3
#error "espnow2mqtt needs a newer ESP32 platform. PlatformIO: set platform = espressif32@9.0.0 in platformio.ini. Arduino IDE: update esp32 by Espressif in the Boards Manager."
#include "stop-here"  // or hundreds of other errors follow
#endif
#endif
