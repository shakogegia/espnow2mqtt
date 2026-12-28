# Print a case

A case for the bridge that you can 3D print. It has two parts that snap together, without screws, glue or supports.

![The case, closed, with a USB cable plugged in](images/case.webp)

The case for the ESP32-C3 SuperMini and the one for an ESP32-C6 with an external antenna have been printed, and both fit well.

## Pick your board

Measure your board before you print, because boards with the same name can differ by a millimeter or more. Print the base first and try your board in it.

| Board | Circuit board | Pins | Files | With an [external antenna](#external-antenna) |
|---|---|---|---|---|
| ESP32-C3 SuperMini | 22.5 × 18 mm | none | [base](../enclosure/stl/c3_supermini-base.stl), [lid](../enclosure/stl/c3_supermini-lid.stl) | [base](../enclosure/stl/c3_supermini-antenna-base.stl), [lid](../enclosure/stl/c3_supermini-antenna-lid.stl) |
| Seeed XIAO ESP32 | 21 × 17.8 mm | none | [base](../enclosure/stl/xiao-base.stl), [lid](../enclosure/stl/xiao-lid.stl) | [base](../enclosure/stl/xiao-antenna-base.stl), [lid](../enclosure/stl/xiao-antenna-lid.stl) |
| ESP32-DevKitC V4 | 48.2 × 27.9 mm | soldered | [base](../enclosure/stl/devkitc_v4-base.stl), [lid](../enclosure/stl/devkitc_v4-lid.stl) | [base](../enclosure/stl/devkitc_v4-antenna-base.stl), [lid](../enclosure/stl/devkitc_v4-antenna-lid.stl) |
| ESP32 DevKit V1, 30 pins | 51.5 × 28.4 mm | soldered | [base](../enclosure/stl/devkit_v1-base.stl), [lid](../enclosure/stl/devkit_v1-lid.stl) | [base](../enclosure/stl/devkit_v1-antenna-base.stl), [lid](../enclosure/stl/devkit_v1-antenna-lid.stl) |
| ESP32-S3-DevKitC-1 | 62.7 × 25.4 mm | soldered | [base](../enclosure/stl/s3_devkitc-base.stl), [lid](../enclosure/stl/s3_devkitc-lid.stl) | [base](../enclosure/stl/s3_devkitc-antenna-base.stl), [lid](../enclosure/stl/s3_devkitc-antenna-lid.stl) |

The length is without the USB port and without an antenna that sticks out. Many ESP32-S3 boards sold as DevKitC-1 are copies that are 28 mm wide. They need [their own size](#another-board).

![The five sizes](images/case-sizes.webp)

## Print it

- PLA or PETG, 0.4 mm nozzle, 0.2 mm layers, no supports. Don't use filament with metal or carbon fiber, because it can block the radio.
- Print the files the way they are. The lid lies on its top.
- A light color for the lid lets the board's LED shine through the dot. How well depends on the board and the filament.
- The smallest case takes about 6 g of filament and half an hour, the largest about 21 g and two hours.

## Put it together

![The lid, the board and the base](images/case-parts.webp)

1. [Install the bridge](bridges.md) first. The lid covers the BOOT button.
2. Hold the board at an angle and slide the end with the antenna below the two lips.
3. Lower the end with the USB port until the board lies flat.
4. Press the lid on until it clicks.

To open it, twist a small flat screwdriver in the slot opposite the USB port.

## With an external antenna {#external-antenna}

If your board has a [socket for an antenna](boards.md#antenna-pin), take the files in the last column of [the table](#pick-your-board). They have a hole for the antenna's connector and room for its cable.

![The case with an antenna, closed](images/case-antenna.webp)

**What fits:** a 2.4 GHz antenna with a cable that has an SMA or RP-SMA connector at one end and a small u.FL plug, also called IPEX, at the other. Both connectors have the same thread, but the antenna and its cable must be the same kind. A cable of 10 to 15 cm fits best.

Print the base first, and try the connector and the board in it.

![The base with the connector, the cable and the board](images/case-antenna-open.webp)

1. Take the nut and the washer off the connector. From the inside, push it through the hole, with its hexagon between the two ribs.
2. Put the washer and the nut on from the outside, and tighten the nut with an 8 mm wrench. Don't use much force.
3. Press the small plug straight down on the board's socket until it clicks. Connect it while the board has no power.
4. Put the board in, as [above](#put-it-together), and lay the cable in loose loops behind it. Don't fold it sharply.
5. Press the lid on, and screw the antenna on by hand.

To open this case, use the slot in its long side. The antenna can stay on.

Some boards use the socket only after you [choose the external antenna](boards.md#antenna-pin). On others, such as the ESP32-C3 SuperMini Plus, you have to solder a small bridge on the board.

The cases for small boards have a flat foot below the antenna. Without it, they would tip over.

## Another board

The case is drawn in [OpenSCAD](https://openscad.org), which is free, and adapts to any ESP32 board with its USB port at one end.

1. Open [`enclosure/bridge.scad`](../enclosure/bridge.scad) and show the Customizer in the **Window** menu.
2. Set **board** to **Custom** and enter the measurements under **Custom board**. If no pins are soldered to the board, set **headers** to **No**.
3. For an external antenna, set **antenna** to **Yes**.
4. Set **part** to **Base**, press F6 to render and F7 to save the STL file. Do the same with **Lid**.

If it doesn't fit well, change these under **Fit**:

| Problem | Change |
|---|---|
| The board doesn't go in | More `board_gap` |
| The lid doesn't go on | More `lid_gap` |
| The lid is loose | More `snap`, or less `lid_gap` |
| The antenna's connector doesn't go in | More `antenna_hole`, or `antenna_hex` if its hexagon is wider than 8 mm |
