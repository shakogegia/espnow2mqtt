# Print a case

A case for the bridge that you can 3D print. It has two parts that snap together, without screws, glue or supports.

![The case, closed, with a USB cable plugged in](images/case.webp)

**Nobody has printed it yet.** The pictures are renders, and the fit is checked only on the computer model. Print the base first and try your board in it. Then please [tell us how it fits](https://github.com/shakogegia/espnow2mqtt/issues/new/choose).

## Pick your board

Measure your board before you print. Boards with the same name can differ by a millimeter or more.

| Board | Circuit board | Pins | Files |
|---|---|---|---|
| ESP32-C3 SuperMini | 22.5 × 18 mm | none | [base](../enclosure/stl/c3_supermini-base.stl), [lid](../enclosure/stl/c3_supermini-lid.stl) |
| Seeed XIAO ESP32 | 21 × 17.8 mm | none | [base](../enclosure/stl/xiao-base.stl), [lid](../enclosure/stl/xiao-lid.stl) |
| ESP32-DevKitC V4 | 48.2 × 27.9 mm | soldered | [base](../enclosure/stl/devkitc_v4-base.stl), [lid](../enclosure/stl/devkitc_v4-lid.stl) |
| ESP32 DevKit V1, 30 pins | 51.5 × 28.4 mm | soldered | [base](../enclosure/stl/devkit_v1-base.stl), [lid](../enclosure/stl/devkit_v1-lid.stl) |
| ESP32-S3-DevKitC-1 | 62.7 × 25.4 mm | soldered | [base](../enclosure/stl/s3_devkitc-base.stl), [lid](../enclosure/stl/s3_devkitc-lid.stl) |

The length is without the USB port and without an antenna that sticks out. Many ESP32-S3 boards sold as DevKitC-1 are copies that are 28 mm wide. They need [their own size](#another-board).

![The five sizes](images/case-sizes.webp)

## Print it

- PLA or PETG, 0.4 mm nozzle, 0.2 mm layers, no supports. Don't use filament with metal or carbon fiber, because it can block the radio.
- Print the files the way they are. The lid lies on its top.
- A light color for the lid lets the board's LED shine through the dot. How well depends on the board and the filament.
- The smallest case takes about 6 g of filament and half an hour, the largest about 21 g and two hours.

## Put it together

![The lid, the board and the base](images/case-parts.webp)

1. [Install the bridge](flash.md) first. The lid covers the BOOT button.
2. Hold the board at an angle and slide the end with the antenna below the two lips.
3. Lower the end with the USB port until the board lies flat.
4. Press the lid on until it clicks.

To open it, twist a small flat screwdriver in the slot opposite the USB port.

## Another board

The case is drawn in [OpenSCAD](https://openscad.org), which is free, and adapts to any ESP32 board with its USB port at one end.

1. Open [`enclosure/bridge.scad`](../enclosure/bridge.scad) and show the Customizer in the **Window** menu.
2. Set **board** to **Custom** and enter the measurements under **Custom board**. If no pins are soldered to the board, set **headers** to **No**.
3. Set **part** to **Base**, press F6 to render and F7 to save the STL file. Do the same with **Lid**.

If it doesn't fit well, change these under **Fit**:

| Problem | Change |
|---|---|
| The board doesn't go in | More `board_gap` |
| The lid doesn't go on | More `lid_gap` |
| The lid is loose | More `snap`, or less `lid_gap` |
