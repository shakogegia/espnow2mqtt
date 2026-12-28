# Control things with a device

A device can control your home, not only report to it. A button on a battery can turn on a lamp of another brand, and a small display can show if a door is open. There are three ways:

| | [An automation](button-automation.md) | [Direct control](direct-control.md) | [The device decides](device-actions.md) |
|---|---|---|---|
| What happens | Home Assistant does something when you press a button | The bridge switches a light when you press a button, or when a sensor notices something | The device runs an action, or reads a state |
| Good for | Almost everything | Lights that must work while Home Assistant is off, also only when it is dark | Displays, and devices with rules of their own |
| It can control | Everything in Home Assistant | Your other ESP-NOW devices | What you allow |
| You set it up | In Home Assistant's automations | On the ESP-NOW page | In the device's config, and you allow it once |

**Not sure? Take [an automation](button-automation.md).** Direct control is for lights that have to work at any time.
