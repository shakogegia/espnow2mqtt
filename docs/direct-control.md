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
4. Under **Only if**, choose if something else has to be true, such as [that it is dark](#only-if).
5. Under **And then**, choose if it ends by itself, and after what time.
6. Press the button to try it, or select **Try it now** on the new row, the arrow next to its switch. The bridge then does what it does after a press, so you see if it works without a walk to the button or a wait for the sensor.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-direct-control-dialog-dark.webp">
  <img width="340" src="./images/page-direct-control-dialog-light.webp" alt="The dialog: when the soil moisture goes below 30%, turn the LED on, and turn it off again 10 minutes after it is above 33%.">
</picture>

Each row then has what starts it on the left and what it does on the right. Below a sensor is its value now, and below a button when it was last pressed. If the row looks at something else first, that is there too.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-direct-control-dark.webp">
  <img width="560" src="./images/page-direct-control-light.webp" alt="Direct control on the page of the desk panel: a press of the hall button toggles its LED, and the lid of the mailbox, only when it is dark, and the soil moisture turn it on for a while. Each row has a switch and buttons to try it, change it and remove it. The first row says that it ran just now.">
</picture>

The pencil changes a row, and the cross removes it. If that was a mistake, select **Undo** in the message at the bottom.

The switch turns a row off for a while, such as when a light should not follow its motion sensor during a party. The row stays in the list, and the switch turns it on again. Home Assistant keeps what is turned off, so it is still off after a restart of Home Assistant or of the bridge.

Below what a row does, it says when the bridge last ran it, such as **Ran 2 min ago**. If the bridge could not do it, the row says why:

- The light **was not listening**. It sleeps, or it is off or out of range. It gets the command only if it is back within a minute. One that turns off what direct control has turned on waits for up to a day.
- It **waits until both devices have the same bridge**. [Move](another-bridge.md#move) one of them.
- The bridge **no longer has** the light, or the light **no longer has this control**. Pair it again, or remove the row.

The same is in **Recent activity**, so you also see it later. Home Assistant keeps this until it restarts. **Try it now** and these lines need the newest firmware on the bridge.

Once there is some direct control, the first page of **ESP-NOW** lists all of it below the devices, and you can add more there.

## Find the right button and light

With four lamps named "Lamp 1" to "Lamp 4", it is hard to know which is which. So you don't have to go by the names:

- **Press the button.** Select **Find it by pressing the button**, and press it, or let the sensor notice something. It shows up in a short list, with the kind of press. Select **Use**. If you add direct control on the first page, the dialog listens at once.
- **Let a light blink.** Next to a light or a switch, select **Blink**. It turns off and on once, and is then as it was.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-direct-control-find-dark.webp">
  <img width="340" src="./images/page-direct-control-find-light.webp" alt="The dialog has just heard a press of the hall button and a new value of the soil moisture, each with a button Use. Below, most lights and switches have a button Blink.">
</picture>

The dialog hears only devices that have the same bridge. A sensor that measures shows up when its value changes, and one on a battery reports only now and then, so choose those from the list. **Blink** isn't there for a device that sleeps, is silent or has not said yet if it is on, and not for a fan, a siren or a blind.

If the switch runs something else than a light, such as a pump, **Blink** starts or stops that for a second.

Both need version 0.46.0 or later of the integration, and nothing new on the bridge or the devices.

## What it can do

These are a few examples of what you can choose:

| When this happens | Do this | And then |
|---|---|---|
| A button is pressed | Toggle the light | |
| A button is pressed | Turn the light on | Turn it off after 5 minutes |
| A button is pressed | Toggle the light of the stairs | Turn it off again after 5 minutes |
| A button is pressed | Open, stop or close the blind, one with each press | |
| A button is held | Make the light brighter | |
| A motion sensor detects something | Turn the light on | Turn it off 5 minutes after the motion ends |
| The humidity goes above 60 % | Turn the fan on | Turn it off 10 minutes after the humidity is below 57 % |
| The light level goes above 20000 lx | Close the blind | Open it when the level is below 15000 lx |
| A button is pressed | Move the blind to 40% | |
| A motion sensor detects something | Turn the light on at 20% in a warm white | Turn it off 2 minutes after the motion ends |

It can toggle a light, a switch, a fan, a humidifier or a siren or turn it on or off, and open, close or stop a blind. A light with a brightness can turn on at the one that you choose, and a press can make it brighter or darker by a fifth.

Some things take a value, and the dialog shows a field for it when they can:

- A light turns on in a warm or cold white, or in a color. Under **Light color**, choose which, and then the color temperature in kelvin or the color.
- A fan turns on at one of its speeds.
- A blind moves to a position: select **Set position**. 0% is closed, and 100% is open.

Without a value, a light and a fan turn on as they were the last time.

Two things are made for a single button:

- **Toggle** with **Turn off again** is for a light that should not stay on, such as on the stairs. A press turns it on for the time that you choose. A press while it is on turns it off at once, for whoever is through already.
- **One button** runs a blind. The first press opens it, a press while it moves stops it, and the next one sends it back the other way. A blind that doesn't say that it moves opens and closes in turn.

Both need the newest firmware on the bridge. The dialog doesn't offer them to a bridge that is older, so [update the bridge](bridge.md#updates) if they are missing.

For more than one light, tick all of them. They share a row, and you change them together. A light and a blind can't share one, because nothing fits both.

The time can be anything up to a day: select **Another time**.

## Only if

A row can look at something else before it does anything. So a motion sensor turns on the light in the evening, and leaves it off during the day. Under **Only if**, choose what has to be true at the moment of the press or the motion:

| Only if | What the bridge looks at |
|---|---|
| It is dark | A light level sensor, and a limit in lux |
| At certain times | The time of the day, such as from 22:00 until 06:00 |
| Something is on or off | A light, a switch, a fan, or a sensor for a door or a window |
| A value is… | Any other sensor, above or below a limit |

The dialog shows how it is now, and if the row would do something. When a press or a motion did nothing, the row says why, such as **Did nothing just now, because Light level was not below 40 lx**.

- **What it looks at has the same bridge too.** So this also works while Home Assistant is off.
- **A light that is on stays on for who is still there**, although its own light makes the room bright. As long as the row has it on, every new motion starts the time again.
- **If the bridge doesn't know, it does it.** A light that is on for nothing is better than none. That is so when a sensor is silent, and when it has said nothing since the bridge started.
- **The bridge has the time from Home Assistant**, and keeps it while that is off. After a power cut, a row with a time runs at any hour until Home Assistant is back.
- **For the same press and the same light, you can have several rows** if each one needs something else. So a motion turns on a bright light in the evening, and a dim one at night.
- It needs the newest firmware on the bridge. The dialog doesn't offer it to a bridge that is older, so [update the bridge](bridge.md#updates) if it is missing. A bridge that gets older firmware again does nothing for these rows.

For more than one condition, make an automation.

## How it ends

- Every new press or motion starts the time again.
- If the light was on already, it stays on. It also stays on if you, an automation or another button turn it on in the meantime.
- If two motion sensors turn on the same light, it goes off after the last of them.
- If the sensor falls silent, that counts as the end. So a fan stops if the battery of its sensor is empty.
- If the bridge restarts in the meantime, it still turns the light off.
- If the light is out of reach at the end, the bridge turns it off as soon as it is back, for up to a day. That also holds if you turn it off earlier, while it is out of reach. A light that got its power back in the meantime, such as at the switch on the wall, stays on.

A measurement starts something once, when it passes the limit. It has to pass the second limit before it can start it again, so a value that goes up and down a little switches nothing all the time.

## Automations that do the same

If an automation already does the same, both act, and a light that toggles twice stays as it was. The page finds many of these automations and names them, in the row and in the dialog. Select **Turn the automation off**, or **Keep both** if you want that. Next to a row with [Only if](#only-if), such an automation also acts when that isn't true.

Some automations use only ESP-NOW devices, such as one that toggles a light after a press of a button. Then the bridge can do it, and it also works while Home Assistant is off. The page lists them under **Direct control**:

1. Select **Move to direct control**. The dialog has everything from the automation.
2. Select **Move**. This also turns the automation off. It isn't deleted, so you can turn it on again.

**Not now** takes the automation off this list.

The page offers only automations that the bridge can do in exactly the same way: one trigger, no conditions, and one thing to do. It doesn't find every automation that does the same, such as one with a template. Before version 0.45.0 of the integration, it doesn't look for automations.

## Good to know

- A light does one thing after the same press, unless each row needs [something else](#only-if). If you add something else for the same press and the same light, it takes the place of what was there, and the dialog says so.
- If you forget the device that a row looks at, the row does nothing any more, and says so.
- Both devices have to be paired with the same bridge. It runs up to 64 of these. Only the bridge needs an update for this, not the devices.
- What you control should be always on. A device that sleeps does it after a press only if it wakes up within a minute.
- Locks, valves, and covers that are a door, a garage door or a gate can't be controlled this way, and neither can settings.
- If something else pairs under the address of the button, it gets nothing of this. If you forget the button and pair it again, the page asks if it is still the same device. Select **Use again**, and everything is as before.
- If you [replace the bridge](backup.md#replace-a-broken-bridge), the new one goes on with all of this.
- After a restart, the bridge reads from the MQTT broker if a light is on. If it can't, because the broker is off or the values of the light expire, the first press turns it on. The first value of a sensor starts only what also ends by itself.
- A bridge on Wi-Fi still needs the router. If that is off, nothing works.

Home Assistant still gets every press, so you can use the same button in automations for other things.
