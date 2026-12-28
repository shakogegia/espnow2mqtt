// How much a board needs in deep sleep, in µA. The page fills it in for the estimate of a battery,
// and docs/battery.md shows it as a table.
//
// To add a board, put it under its maker, in alphabetical order:
//
//   id       Stays the same forever, because Home Assistant keeps it for each device
//   name     Without the maker, because the list shows that above it
//   current  With a battery at the board's own connector, unless the note says something else
//   from     Who says so, and "source" is the link to it. An own measurement can be a GitHub issue
//   note     What somebody has to know about the number, if there is something
//
// The number is for the board as it comes, or its name says what to change on it.

const MAKER = "Its maker";
const MEASURED = "A measurement";

export const MAKERS = [
  {
    maker: "Adafruit",
    boards: [
      {
        id: "adafruit-esp32-feather-v2",
        name: "ESP32 Feather V2",
        current: 70,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-esp32-feather-v2/power-management",
      },
      {
        id: "adafruit-esp32-c6-feather",
        name: "ESP32-C6 Feather",
        current: 72,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-esp32-c6-feather/low-power-use",
      },
      {
        id: "adafruit-esp32-s2-feather",
        name: "ESP32-S2 Feather",
        current: 30,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-esp32-s2-feather",
        note: "With the power of its LED and I2C off",
      },
      {
        id: "adafruit-esp32-s2-reverse-tft-feather",
        name: "ESP32-S2 Reverse TFT Feather",
        current: 40,
        from: MAKER,
        source: "https://learn.adafruit.com/esp32-s2-reverse-tft-feather/overview",
        note: "With the display off",
      },
      {
        id: "adafruit-esp32-s2-tft-feather",
        name: "ESP32-S2 TFT Feather",
        current: 100,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-esp32-s2-tft-feather?view=all",
        note: "With the display off",
      },
      {
        id: "adafruit-esp32-s3-feather",
        name: "ESP32-S3 Feather",
        current: 100,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-esp32-s3-feather/overview",
        note: "With the power of its LED and I2C off",
      },
      {
        id: "adafruit-esp32-s3-reverse-tft-feather",
        name: "ESP32-S3 Reverse TFT Feather",
        current: 100,
        from: MAKER,
        source: "https://learn.adafruit.com/esp32-s3-reverse-tft-feather/overview",
        note: "With the display off",
      },
      {
        id: "adafruit-esp32-s3-tft-feather",
        name: "ESP32-S3 TFT Feather",
        current: 70,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-esp32-s3-tft-feather/low-power-usage",
        note: "With the display off",
      },
      {
        id: "adafruit-itsybitsy-esp32",
        name: "ItsyBitsy ESP32",
        current: 11,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-itsybitsy-esp32/low-power-use",
      },
      {
        id: "adafruit-magtag",
        name: "MagTag",
        current: 250,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-magtag?view=all",
        note: "With its LEDs and speaker off",
      },
      {
        id: "adafruit-qt-py-esp32-pico",
        name: "QT Py ESP32 Pico",
        current: 74,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-qt-py-esp32-pico/low-power-usage",
      },
      {
        id: "adafruit-qt-py-esp32-c3",
        name: "QT Py ESP32-C3",
        current: 290,
        from: MAKER,
        source: "https://learn.adafruit.com/adafruit-qt-py-esp32-c3-wifi-dev-board/low-power-usage",
      },
    ],
  },
  {
    maker: "Arduino",
    boards: [
      {
        id: "arduino-nano-esp32",
        name: "Nano ESP32",
        current: 2600,
        from: "Measurements",
        source: "https://forum.arduino.cc/t/power-hungry-in-deep-sleep/1204775",
        note: "They go from 1750 to 4000 µA",
      },
    ],
  },
  {
    maker: "DFRobot",
    boards: [
      {
        id: "dfrobot-beetle-esp32-c6",
        name: "Beetle ESP32-C6",
        current: 37,
        from: MAKER,
        source: "https://wiki.dfrobot.com/dfr1117/",
        note: "Version 1.0 needs 14 µA",
      },
      {
        id: "dfrobot-firebeetle-2-esp32-c5",
        name: "FireBeetle 2 ESP32-C5",
        current: 21,
        from: MAKER,
        source: "https://wiki.dfrobot.com/dfr1222/",
      },
      {
        id: "dfrobot-firebeetle-2-esp32-c6",
        name: "FireBeetle 2 ESP32-C6",
        current: 36,
        from: MAKER,
        source: "https://wiki.dfrobot.com/dfr1075/",
        note: "Version 1.0 needs 16 µA",
      },
      {
        id: "dfrobot-firebeetle-2-esp32-e",
        name: "FireBeetle 2 ESP32-E",
        current: 520,
        from: MEASURED,
        source: "https://lucidar.me/en/esp32/power-consumption-of-esp32/",
        note: "At 5 V",
      },
      {
        id: "dfrobot-firebeetle-2-esp32-e-cut",
        name: "FireBeetle 2 ESP32-E, low-power pad cut",
        current: 13,
        from: MAKER,
        source: "https://wiki.dfrobot.com/dfr1139/",
      },
      {
        id: "dfrobot-firebeetle-esp32",
        name: "FireBeetle ESP32",
        current: 10,
        from: MEASURED,
        source: "https://lucidar.me/en/esp32/power-consumption-of-esp32/",
        note: "At 5 V",
      },
    ],
  },
  {
    maker: "Espressif",
    boards: [
      {
        id: "espressif-esp32-devkitc-v4",
        name: "ESP32-DevKitC V4",
        current: 3800,
        from: MEASURED,
        source: "https://lucidar.me/en/esp32/power-consumption-of-esp32/",
        note: "At 5 V",
      },
      {
        id: "espressif-esp32-s3-devkitc-1",
        name: "ESP32-S3-DevKitC-1",
        current: 2000,
        from: MEASURED,
        source: "https://forum.arduino.cc/t/esp32-dev-module-optimized-for-battery/1448643/29",
        note: "At its 3.3 V pin. Through USB, it needs 6000 µA",
      },
    ],
  },
  {
    maker: "EzSBC",
    boards: [
      {
        id: "ezsbc-esp32-01",
        name: "ESP32-01",
        current: 12,
        from: MEASURED,
        source: "https://github.com/grillbaer/esp32-power-consumption-test",
      },
    ],
  },
  {
    maker: "Heltec",
    boards: [
      {
        id: "heltec-vision-master-e290",
        name: "Vision Master E290",
        current: 18,
        from: MAKER,
        source: "https://resource.heltec.cn/download/HT-VME290/HT-VME290-Datasheet.pdf",
      },
      {
        id: "heltec-wifi-kit-32-v3",
        name: "WiFi Kit 32 V3",
        current: 15,
        from: MAKER,
        source: "https://resource.heltec.cn/download/WiFi_Kit_32_V3/HTIT-WiFi%20kit32_V3(Rev1.1).pdf",
      },
      {
        id: "heltec-wifi-lora-32-v3",
        name: "WiFi LoRa 32 V3",
        current: 15,
        from: MAKER,
        source: "https://resource.heltec.cn/download/WiFi_LoRa_32_V3/HTIT-WB32LA_V3(Rev1.1).pdf",
        note: "With its LoRa radio off",
      },
      {
        id: "heltec-wifi-lora-32-v4",
        name: "WiFi LoRa 32 V4",
        current: 15,
        from: MEASURED,
        source: "https://forum.arduino.cc/t/esp32-dev-module-optimized-for-battery/1448643/29",
        note: "With its LoRa radio off",
      },
      {
        id: "heltec-wireless-paper",
        name: "Wireless Paper",
        current: 20,
        from: MAKER,
        source: "https://resource.heltec.cn/download/Wireless_Paper/Wireless-Paper.pdf",
      },
    ],
  },
  {
    maker: "LilyGO",
    boards: [
      {
        id: "lilygo-esp32-oled",
        name: "ESP32 OLED",
        current: 9400,
        from: MEASURED,
        source: "https://github.com/grillbaer/esp32-power-consumption-test",
        note: "At 5 V",
      },
      {
        id: "lilygo-t-display",
        name: "T-Display",
        current: 260,
        from: MEASURED,
        source:
          "https://done.land/components/microcontroller/families/esp/esp32/developmentboards/esp32s/t-display/",
        note: "With the display off, and about 9000 µA without that",
      },
      {
        id: "lilygo-t-oi-plus",
        name: "T-OI Plus",
        current: 830,
        from: MEASURED,
        source: "https://community.lilygo.cc/post/150",
        note: "Most of it is for the red LED",
      },
      {
        id: "lilygo-t7-s3",
        name: "T7-S3",
        current: 35,
        from: "A photo of its maker",
        source: "https://github.com/Xinyuan-LilyGO/T7-S3#sleep-test",
      },
    ],
  },
  {
    maker: "M5Stack",
    boards: [
      {
        id: "m5stack-stamp-s3",
        name: "Stamp-S3",
        current: 311,
        from: MAKER,
        source: "https://docs.m5stack.com/en/core/Stamp-S3",
        note: "At its 5 V pin",
      },
    ],
  },
  {
    maker: "NodeMCU",
    boards: [
      {
        id: "nodemcu-esp-12e",
        name: "ESP-12E (ESP8266)",
        current: 10000,
        from: MEASURED,
        source:
          "https://forum.arduino.cc/t/nodemcu-12e-and-esp8266-low-current-mods-to-use-lipo-battery/628437",
        note: "At its 3.3 V pin",
      },
      {
        id: "nodemcu-esp-32s",
        name: "ESP-32S",
        current: 4700,
        from: MEASURED,
        source: "https://github.com/grillbaer/esp32-power-consumption-test",
        note: "At 5 V",
      },
    ],
  },
  {
    maker: "Olimex",
    boards: [
      {
        id: "olimex-esp32-devkit-lipo",
        name: "ESP32-DevKit-LiPo",
        current: 65,
        from: MAKER,
        source:
          "https://www.hackster.io/news/olimex-s-esp32-devkit-lipo-gets-battery-monitoring-ultra-low-power-sleep-in-new-board-revisions-936f288e0048",
        note: "Revision C, with its LED disabled",
      },
      {
        id: "olimex-esp32-s2-devkit-lipo",
        name: "ESP32-S2-DevKit-LiPo",
        current: 750,
        from: MEASURED,
        source: "https://www.olimex.com/forum/index.php?msg=31492",
      },
      {
        id: "olimex-esp32-s2-devkit-lipo-cut",
        name: "ESP32-S2-DevKit-LiPo, LED jumper open",
        current: 30,
        from: MEASURED,
        source: "https://www.olimex.com/forum/index.php?msg=31492",
      },
      {
        id: "olimex-esp32-s3-devkit-lipo",
        name: "ESP32-S3-DevKit-LiPo",
        current: 200,
        from: MAKER,
        source: "https://www.olimex.com/Products/IoT/ESP32-S3/ESP32-S3-DevKit-Lipo/open-source-hardware",
      },
    ],
  },
  {
    maker: "Seeed Studio",
    boards: [
      {
        id: "seeed-xiao-esp32-c3",
        name: "XIAO ESP32-C3",
        current: 44,
        from: MAKER,
        source: "https://www.seeedstudio.com/blog/2026/01/14/xiao-esp32-s3-c3-c6-comparison/",
      },
      {
        id: "seeed-xiao-esp32-c5",
        name: "XIAO ESP32-C5",
        current: 15,
        from: MAKER,
        source:
          "https://www.cnx-software.com/2026/01/16/xiao-esp32-c5-a-tiny-usb-c-iot-board-with-dual-band-wifi-6-bluetooth-5-0-le-zigbee-and-thread-connectivity/",
        note: "Through USB, it needs 375 µA",
      },
      {
        id: "seeed-xiao-esp32-c6",
        name: "XIAO ESP32-C6",
        current: 15,
        from: MAKER,
        source: "https://www.seeedstudio.com/blog/2026/01/14/xiao-esp32-s3-c3-c6-comparison/",
      },
      {
        id: "seeed-xiao-esp32-s3",
        name: "XIAO ESP32-S3",
        current: 14,
        from: MAKER,
        source: "https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/",
      },
      {
        id: "seeed-xiao-esp32-s3-plus",
        name: "XIAO ESP32-S3 Plus",
        current: 34,
        from: MAKER,
        source: "https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/",
      },
      {
        id: "seeed-xiao-esp32-s3-sense",
        name: "XIAO ESP32-S3 Sense",
        current: 3000,
        from: MAKER,
        source: "https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/",
        note: "With its camera board",
      },
    ],
  },
  {
    maker: "Smart Bee Designs",
    boards: [
      {
        id: "smartbee-data-logger",
        name: "Bee Data Logger",
        current: 21,
        from: MAKER,
        source:
          "https://hackster.io/news/smart-bee-design-s-bee-data-logger-is-a-compact-low-power-board-built-atop-espressif-s-esp32-s3-59786f1bdeb6",
      },
      {
        id: "smartbee-bee-s3",
        name: "Bee S3",
        current: 20,
        from: MAKER,
        source:
          "https://www.cnx-software.com/2022/09/26/bee-s3-ultra-low-power-esp32-s3-board-can-last-several-years-on-a-lipo-battery/",
      },
    ],
  },
  {
    maker: "SparkFun",
    boards: [
      {
        id: "sparkfun-esp32-thing-plus",
        name: "ESP32 Thing Plus",
        current: 4000,
        from: MEASURED,
        source: "https://community.sparkfun.com/t/esp32-thing-plus-deep-sleep/37081",
      },
      {
        id: "sparkfun-esp32-thing-plus-usb-c",
        name: "ESP32 Thing Plus (USB-C)",
        current: 2500,
        from: MAKER,
        source: "https://docs.sparkfun.com/SparkFun_Thing_Plus_ESP32_WROOM_C/hardware_overview/",
      },
      {
        id: "sparkfun-esp32-thing-plus-usb-c-cut",
        name: "ESP32 Thing Plus (USB-C), LED jumpers cut",
        current: 850,
        from: MAKER,
        source: "https://docs.sparkfun.com/SparkFun_Thing_Plus_ESP32_WROOM_C/hardware_overview/",
      },
    ],
  },
  {
    maker: "SuperMini",
    boards: [
      {
        id: "supermini-esp32-c3",
        name: "ESP32-C3 SuperMini",
        current: 43,
        from: "Its sellers",
        source: "https://www.espboards.dev/blog/esp32-super-mini-comparison/",
        note: "There are many versions. One with a power LED needs more",
      },
      {
        id: "supermini-esp32-c6",
        name: "ESP32-C6 SuperMini",
        current: 54,
        from: MEASURED,
        source: "https://www.espboards.dev/blog/esp32-super-mini-comparison/",
        note: "At its 3.3 V pin, it needs 390 µA",
      },
    ],
  },
  {
    maker: "ThingPulse",
    boards: [
      {
        id: "thingpulse-epulse",
        name: "ePulse",
        current: 25,
        from: MAKER,
        source: "https://thingpulse.com/product/epulse-low-power-esp32-development-board/",
        note: "At 3.3 V",
      },
      {
        id: "thingpulse-epulse-feather",
        name: "ePulse Feather",
        current: 27,
        from: MAKER,
        source: "https://thingpulse.com/product/epulse-feather-low-power-esp32-development-board/",
        note: "At 4.2 V, and 12 µA at 3.3 V",
      },
      {
        id: "thingpulse-epulse-feather-c6",
        name: "ePulse Feather C6",
        current: 18,
        from: MAKER,
        source:
          "https://www.hackster.io/news/the-thingpulse-epulse-feather-c6-risc-v-development-board-promises-an-18-a-low-power-sleep-mode-9fba6bbe4351",
        note: "Above 3.3 V, and 33 µA below that",
      },
    ],
  },
  {
    maker: "Unexpected Maker",
    boards: [
      {
        id: "unexpectedmaker-tinyc6",
        name: "TinyC6",
        current: 20,
        from: MAKER,
        source: "https://www.adafruit.com/product/6561",
      },
      {
        id: "unexpectedmaker-tinypico",
        name: "TinyPICO",
        current: 20,
        from: MAKER,
        source: "https://shop.pimoroni.com/products/tinypico-esp32",
        note: "With the power of its RGB LED off",
      },
    ],
  },
  {
    maker: "Waveshare",
    boards: [
      {
        id: "waveshare-esp32-c6-zero",
        name: "ESP32-C6-Zero",
        current: 667,
        from: MEASURED,
        source: "https://github.com/espressif/arduino-esp32/discussions/12076",
        note: "At its 3.3 V pin. Most of it is for the RGB LED",
      },
    ],
  },
  {
    maker: "WEMOS",
    boards: [
      {
        id: "wemos-d1-mini",
        name: "D1 mini V3 (ESP8266)",
        current: 2700,
        from: MEASURED,
        source:
          "https://kevinstadler.github.io/notes/wemos-d1-mini-clones-sleep-mode-current-power-consumption-esp8266",
        note: "At its 5 V pin. Copies of it need 100 to 13000 µA",
      },
      {
        id: "wemos-lolin32",
        name: "LOLIN32",
        current: 130,
        from: MEASURED,
        source: "https://github.com/grillbaer/esp32-power-consumption-test",
        note: "Copies of it can need much more",
      },
      {
        id: "wemos-lolin32-lite",
        name: "LOLIN32 Lite",
        current: 4500,
        from: MEASURED,
        source:
          "https://done.land/components/microcontroller/families/esp/esp32/developmentboards/esp32s/lolin32lite/",
      },
    ],
  },
  {
    maker: "Generic",
    boards: [
      {
        id: "generic-battery",
        name: "Generic board, made for a battery",
        current: 100,
        from: "Most need 10 to 150 µA",
      },
      {
        id: "generic-power-led",
        name: "Generic board, with a power LED that stays on",
        current: 5000,
        from: "Most need 2000 to 10000 µA",
      },
    ],
  },
];

const BY_ID = new Map(MAKERS.flatMap(({ boards }) => boards).map((board) => [board.id, board]));

// Undefined for an own number, or for a board from a newer version of this list
export const boardOf = (battery) => BY_ID.get(battery?.board);

// A number that got corrected in this list counts for a device that has the board already
export const sleepCurrent = (battery) => boardOf(battery)?.current ?? battery?.sleep_current;
