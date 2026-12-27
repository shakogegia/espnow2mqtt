# Control a light without Home Assistant

A button or a sensor can control a light, a fan or a blind directly. A press of a button normally goes through the bridge and the MQTT broker to Home Assistant, which then tells the light what to do. If both are ESP-NOW devices, the bridge can do that by itself. Then the button also works while Home Assistant restarts, and while the MQTT broker is off.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/sketches/direct-dark.svg">
  <img width="560" src="./images/sketches/direct-light.svg" alt="A press of the button goes to the bridge, and the bridge toggles the light. Home Assistant, which normally decides what happens, may be off.">
</picture>

## Set it up

1. Open the button or the light on the **ESP-NOW** page.
2. Under **Direct control**, select **Add**.
3. Choose what has to happen, tick what it controls, and select what it does.
4. Under **And then**, choose if it ends by itself, and after what time.
5. Press the button to try it, or let the sensor notice something.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-direct-control-dialog-dark.webp">
  <img width="340" src="./images/page-direct-control-dialog-light.webp" alt="The dialog: when the soil moisture goes below 30%, turn the LED on, and turn it off again 10 minutes after it is above 33%.">
</picture>

Each row then has what starts it on the left and what it does on the right. Below a sensor is its value now, and below a button when it was last pressed.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-direct-control-dark.webp">
  <img width="560" src="./images/page-direct-control-light.webp" alt="Direct control on the page of the desk panel: a press of the hall button toggles its LED, and the lid of the mailbox and the soil moisture turn it on for a while.">
</picture>

The pencil changes a row, and the cross removes it. If that was a mistake, select **Undo** in the message at the bottom.

The switch turns a row off for a while, such as when a light should not follow its motion sensor during a party. The row stays in the list, and the switch turns it on again. Home Assistant keeps what is turned off, so it is still off after a restart of Home Assistant or of the bridge.

Once there is some direct control, the first page of **ESP-NOW** lists all of it below the devices, and you can add more there.

## What it can do

These are a few examples of what you can choose:

| When this happens | Do this | And then |
|---|---|---|
| A button is pressed | Toggle the light | |
| A button is pressed | Turn the light on | Turn it off after 5 minutes |
| A button is held | Make the light brighter | |
| A motion sensor detects something | Turn the light on | Turn it off 5 minutes after the motion ends |
| The humidity goes above 60 % | Turn the fan on | Turn it off 10 minutes after the humidity is below 57 % |
| The light level goes above 20000 lx | Close the blind | Open it when the level is below 15000 lx |

It can toggle a light, a switch, a fan, a humidifier or a siren or turn it on or off, and open, close or stop a blind. A light with a brightness can turn on at the one that you choose, and a press can make it brighter or darker by a fifth.

For more than one light, tick all of them. They share a row, and you change them together. A light and a blind can't share one, because nothing fits both.

The time can be anything up to a day: select **Another time**. For anything with conditions, such as only at night, make an automation.

## How it ends

- Every new press or motion starts the time again.
- If the light was on already, it stays on. It also stays on if you, an automation or another button turn it on in the meantime.
- If two motion sensors turn on the same light, it goes off after the last of them.
- If the sensor falls silent, that counts as the end. So a fan stops if the battery of its sensor is empty.
- If the bridge restarts in the meantime, it still turns the light off.
- If the light is out of reach at the end, the bridge turns it off as soon as it is back, for up to a day. A light that got its power back in the meantime, such as at the switch on the wall, stays on.

A measurement starts something once, when it passes the limit. It has to pass the second limit before it can start it again, so a value that goes up and down a little switches nothing all the time.

## Automations that do the same

If an automation already does the same, both act, and a light that toggles twice stays as it was. The page finds many of these automations and names them, in the row and in the dialog. Select **Turn the automation off**, or **Keep both** if you want that.

Some automations use only ESP-NOW devices, such as one that toggles a light after a press of a button. Then the bridge can do it, and it also works while Home Assistant is off. The page lists them under **Direct control**:

1. Select **Move to direct control**. The dialog has everything from the automation.
2. Select **Move**. This also turns the automation off. It isn't deleted, so you can turn it on again.

**Not now** takes the automation off this list.

The page offers only automations that the bridge can do in exactly the same way: one trigger, no conditions, and one thing to do. It doesn't find every automation that does the same, such as one with a template.

## Good to know

- A light does one thing after the same press. If you add something else for the same press and the same light, it takes the place of what was there, and the dialog says so.
- Both devices have to be paired with the same bridge. It runs up to 64 of these. Only the bridge needs an update for this, not the devices.
- What you control should be always on. A device that sleeps does it after a press only if it wakes up within a minute.
- Locks, valves, and covers that are a door, a garage door or a gate can't be controlled this way, and neither can settings.
- If something else pairs under the address of the button, it gets nothing of this. If you forget the button and pair it again, the page asks if it is still the same device. Select **Use again**, and everything is as before.
- If you [replace the bridge](backup.md#replace-a-broken-bridge), the new one goes on with all of this.
- After a restart, the bridge reads from the MQTT broker if a light is on. If it can't, because the broker is off or the values of the light expire, the first press turns it on. The first value of a sensor starts only what also ends by itself.
- A bridge on Wi-Fi still needs the router. If that is off, nothing works.

Home Assistant still gets every press, so you can use the same button in automations for other things.
