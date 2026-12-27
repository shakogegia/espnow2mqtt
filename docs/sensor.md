# Install a ready-made sensor

With this firmware, a board becomes a sensor for temperature, humidity, pressure, light, or a door. You install it from the browser. It finds out by itself what you have connected, and Home Assistant shows only that.

You need:

- A [bridge](bridges.md) that works in Home Assistant.
- An ESP32 with Wi-Fi, or an ESP8266 such as a NodeMCU or a D1 mini.
- One or more of the parts in the next table, and wires.

## 1. Connect the parts {#connect}

Choose what you want to measure. The last column names the pins that the part goes to, and the table after it says where they are on your board.

| Part | Measures | Its pins |
|---|---|---|
| SHT3x, SHT4x, AHT20, HTU21D, SHT2x, Si7021 | Temperature and humidity | SDA and SCL |
| BME280 | Temperature, humidity and pressure | SDA and SCL |
| BMP280 | Temperature and pressure | SDA and SCL |
| BH1750 | Light | SDA and SCL |
| DHT22, DHT11 | Temperature and humidity | DHT |
| DS18B20 | Temperature, also in water | Probe |
| Reed contact of a door or window | Open or closed | Contact, and GND |
| Motion sensor, such as AM312 or HC-SR501 | Motion | Contact |

These are the pins on each chip. **SDA** and **SCL** are the two wires that the parts in the first four rows send their values over. The number is the GPIO number, which most boards have printed next to the pin:

| Chip | SDA | SCL | DHT | Probe | Contact |
|---|---|---|---|---|---|
| ESP32 | 21 | 22 | 19 | 18 | 4 |
| ESP32-S2, ESP32-S3 | 5 | 6 | 8 | 7 | 4 |
| ESP32-C2, ESP32-C3 | 6 | 7 | 10 | 5 | 4 |
| ESP32-C5 | 23 | 24 | 10 | 9 | 1 |
| ESP32-C6 | 22 | 23 | 20 | 21 | 2 |
| ESP32-C61 | 23 | 22 | 25 | 24 | 2 |
| ESP8266 | 4 (**D2**) | 5 (**D1**) | 12 (**D6**) | 14 (**D5**) | 13 (**D7**) |

- Connect the part's **VCC** to **3V3** and its **GND** to **GND**. An HC-SR501 needs **5V** instead.
- Several parts with SDA and SCL can share these two pins. Connect only one of each kind.
- A DS18B20 and a DHT need a resistor between their data pin and 3V3: 4.7 kΩ is right for both. If yours came on a small board, it usually has one already.

## 2. Install the firmware {#install}

Connect the board to a computer with Chrome, Edge, or Firefox 151 or later, and press the button.

<FlashButton firmware="sensor" label="Install the sensor" />

## 3. Pair it {#pair}

1. In Home Assistant, [start pairing](pairing.md): **Pair new device** on the **ESP-NOW** page.
2. Hold the board within about a meter of the bridge, and wait a few seconds. A new board finds the bridge by itself.

**ESP-NOW sensor** appears with what it measures, and a new value comes every 30 seconds. A contact appears after it was closed once, so close the door.

If the sensor doesn't appear, see [A device doesn't pair](pairing.md#a-device-doesn-t-pair). If only one value is missing, check its wires and press **RESET** on the board. If you add a part later, take the power off first. The sensor finds it when it starts again.

For a motion sensor, open the settings of **Contact** in Home Assistant and set **Show as** to **Motion**.

## Run it on a battery {#battery}

An ESP32 can sleep between two reports. Turn on **Save battery** on the device's page in Home Assistant. Then:

- It reports every 5 minutes, and at once when the contact opens or closes.
- It gets a command, such as turning **Save battery** off again, when it next wakes.

Boards with a power LED or a USB chip use a battery up much faster, also while the chip sleeps. An ESP8266 with this firmware is always on.

## Update it {#update}

On an ESP32, Home Assistant offers a new version on the sensor's page and under **Settings**, a few hours after it is out. Select **Install**. The bridge sends it to the sensor, which takes about two minutes and needs no cable. With **Save battery** on, it starts when the sensor next wakes.

You need it only if the new version brings something that you want. An older sensor goes on working with a newer bridge.

An ESP8266, and a sensor that was installed before version 0.15.0, needs the cable: connect the board and press the button under [Install the firmware](#install). If it asks, **don't choose to erase the board**. Then it stays paired and keeps its settings.

## Change something else {#change}

This firmware has fixed pins and times. For other parts, another interval, or a device that also switches something, connect your own [with ESPHome](esphome.md) or [with Arduino](arduino.md). If you install that on the same board, press **Forget device** on its page first.

To pair the sensor again with another bridge, or if it should forget a part that you took off, hold **BOOT** for 3 seconds. After a minute at most, it restarts and looks at what is connected. With **Save battery** on, press **RESET** and hold **BOOT** right after it.
