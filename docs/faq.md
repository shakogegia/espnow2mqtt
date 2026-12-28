# Common questions

Short answers to what people ask first. Each one links to the page with the details.

## Before you start

### Does it work with devices that I bought ready-made?

Only if you can install your own firmware on them. Every device needs this project's code, which you add [in ESPHome](esphome.md) or [in Arduino](arduino.md). Products that use ESP-NOW in their own way don't work with the bridge.

### I have ESPHome devices on Wi-Fi. Can I move them?

Yes. You replace the Wi-Fi part of the config with a few lines and keep the rest. [Convert an existing config](https://shakogegia.github.io/espnow2mqtt/convert) does it for you, and Home Assistant can [keep the old entities](esphome.md#replace) with their history. Keep a device on Wi-Fi if it sends video, sound or other large data.

### Do I need ESPHome?

Not to try it. The bridge, the [test device](test-device.md) and the [ready-made sensor](sensor.md) install from the browser. For your own devices you need ESPHome or Arduino.

### Why does it need MQTT?

All your devices reach Home Assistant through MQTT, which is how they show up there without any setup for each one. If you have no broker, Home Assistant [installs one](start.md#mqtt) in two steps. ESPHome's integration [can't replace it](integration.md#mqtt-or-esphome).

### Does it need the internet or a cloud?

Only to install and update it. What your devices send stays in your home. A bridge that you installed from the browser looks at this website for [new versions](bridge.md#what-is-in-the-firmware), and contacts nothing else outside.

### How is it different from ESPHome's own ESP-NOW?

ESPHome's ESP-NOW parts carry values between ESPHome devices, and the receiving side lists each of them in its YAML. Here, a new device appears in Home Assistant by itself, and you never change the bridge for it. [Alternatives considered](alternatives.md) compares them and other projects.

### What does it cost?

Nothing. It is open source under the [Apache License 2.0](../LICENSE), and comes without a warranty.

## The bridge

### Which board do I need for the bridge?

Any ESP32 with Wi-Fi. A board with a good antenna reaches farther, and [Supported boards](boards.md#bridge-board) says what to look for. An ESP8266 can't be the bridge, but it can be a device.

### Does the bridge have to stay at my computer?

No. A bridge on Wi-Fi needs only power, so it can go on any USB charger. A [bridge on USB](usb.md) is the other way: it uses no Wi-Fi, and plugs into the computer that runs Home Assistant. You can [switch](switch-connection.md) later.

### How many devices can a bridge have?

Up to 64, or 32 before version 0.39.0. A relay counts as one of them. Devices with a lot of sensors can [fill its memory](boards.md#limits-of-one-bridge) before that. For more, add [another bridge](another-bridge.md).

### What if the bridge breaks?

It keeps a [backup](backup.md) of its devices. A new board takes over from it, and you don't pair your devices again.

### Do I have to update my devices when I update the bridge?

No. [A paired device keeps working](bridge.md#devices-keep-working) with every newer bridge.

## Devices

### How far does it reach?

It depends mostly on the antennas of the two boards and on the walls between them, so there is no single number. ESP-NOW uses the same radio as Wi-Fi. The **ESP-NOW** page shows the signal and the packet loss of each device. If one is too far, see [Extend the range](range.md). An ESP32 also has a slower mode that [reaches farther](range.md#long-range-mode).

### Is it a mesh?

Not quite. A device on mains power can be a [relay](relay.md) for devices that are too far from the bridge, and they find it by themselves. That works with up to two relays in a row.

### How long does a battery last?

That depends on how often the device wakes, and on how much current its board uses while it sleeps. [Run on a battery](battery.md#make-the-battery-last) says what helps most.

### Can Home Assistant control a device that sleeps?

Yes. The bridge keeps the command, and the device gets it [when it next wakes](devices.md). A light or a lock should answer at once, so give it mains power.

### Can I update a device without a cable?

Yes, an ESP32 gets new firmware [over ESP-NOW](updates.md). An ESP8266 can do it too, but [with a risk](updates.md#esp8266).

### Is it secure?

Every device has its own key, every packet is encrypted, and repeated packets are refused. Nobody outside the project has reviewed the design yet, so don't use it for locks, alarms or anything that can hurt someone. [Security](design.md#security) has the details.

## When something is off

### What happens while Home Assistant is off?

If a value doesn't arrive, a device on a battery [wakes again](battery.md) after a minute to send it, then after 2, 4 and 8 minutes. A button can still switch a light with [direct control](direct-control.md), which works without Home Assistant.

### What happens if my router changes its Wi-Fi channel?

A bridge on Wi-Fi follows the router, and your devices [search for it](bridge.md#its-wi-fi-channel) by themselves. A fixed 2.4 GHz channel in the router keeps this rare.

### Where can I ask something else?

[Ask a question](https://github.com/shakogegia/espnow2mqtt/issues/new?template=question.yml) on GitHub. If something doesn't work, look at [Troubleshooting](troubleshooting.md) first.
