# Try a test device

This is a quick way to see if your bridge works, before you connect your own devices. The test device needs only a second board and a [bridge](bridges.md) that works: nothing to wire and nothing to fill in. It sends a measurement, and has a switch and a button to try.

1. Connect a second board, an ESP32 or an ESP8266, and install the test device on it. If the bridge is on the same computer, take care to pick the port of the second board. Unplug the second board for a moment to see which port disappears.

   <FlashButton firmware="test-device" label="Install the test device" />

2. In Home Assistant, [start pairing](pairing.md): **Pair new device** and then **Start pairing** on the **ESP-NOW** page, or **Pair new devices** on the bridge's own page.

   <picture>
     <source media="(prefers-color-scheme: dark)" srcset="./images/page-pairing-dark.webp">
     <img width="260" src="./images/page-pairing-light.webp" alt="The page looks for a device for two minutes, and says to power the device now, close to the bridge, or to press its reset button.">
   </picture>

3. Hold the board within about a meter of the bridge. If nothing happens, press its reset button (**RST** or **EN**).

**ESP-NOW test device** appears in Home Assistant. Turn on its **LED** switch, and the LED on the board follows. Press **BOOT** on the board briefly, or **FLASH** on a NodeMCU, and its **Button** event fires. An [automation can start from it](button-automation.md). With **Identify** in Home Assistant, the LED blinks for 5 seconds, which helps if you have several boards. If it doesn't appear, see [A device doesn't pair](pairing.md#a-device-doesn-t-pair).

::: details What it does on each chip
- **ESP32:** it sends the chip's temperature. The switch works with the LED of most ESP32 and ESP32-C3 boards. Other boards wire their LED in another way or have a color LED, which stays dark. The log shows each command.
- **ESP8266:** it sends the supply voltage, and the switch turns on the blue LED. Leave the A0 pin unconnected, because the voltage is measured there.
- **D1 mini and ESP-01:** they have no button. Connect GPIO0 (**D3** on the D1 mini) to GND for a moment instead.
- The oldest ESP-01 boards have less than 1 MB of flash, which is too little.
:::

## What's next

- Connect your own devices, [with ESPHome](esphome.md) or [with Arduino](arduino.md).
- See the [examples](examples.md).
- [See what the ESP-NOW page can do](home-assistant.md) in Home Assistant.
