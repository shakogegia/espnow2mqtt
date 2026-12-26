# Control a light without Home Assistant

A press of a button normally goes through the bridge and the MQTT broker to Home Assistant, which then tells the light what to do. If both are ESP-NOW devices, the bridge can do that by itself. Then the button also works while Home Assistant restarts, and while the MQTT broker is off.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/sketches/direct-dark.svg">
  <img width="560" src="./images/sketches/direct-light.svg" alt="A press of the button goes to the bridge, and the bridge toggles the light. Home Assistant, which normally decides what happens, may be off.">
</picture>

## Set it up

1. Open the button's device on the **ESP-NOW** page.
2. Under **Direct control**, select **Add**.
3. Choose the press, what it controls, and what happens.
4. Press the button to try it.

## What it can do

It can toggle a light, a switch, a fan, a humidifier or a siren or turn it on or off, and open, close or stop a blind.

- If an automation already does the same, turn it off. Otherwise both act, and a light that toggles twice stays as it was.
- Both devices have to be paired with the same bridge, and they need no new firmware for this, only the bridge does. It holds up to 64 of these connections.
- What you control should be always on. A device that sleeps does it only if it wakes up within a minute.
- Locks, valves, and covers that are a door, a garage door or a gate can't be controlled this way, and neither can settings.
- If something else pairs under the address of the button, it gets nothing of this. If you pair the button again yourself, add it again.
- After a restart, the bridge doesn't know if a light is on, so the first press turns it on.
- The bridge still needs its Wi-Fi. If the router is off, nothing works.

Home Assistant still gets every press, so you can use the same button in automations for other things.
