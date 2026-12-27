### Added

- The **ESP-NOW** page lists all [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) of a bridge below the devices, once there is some. You can add, change and remove it there, for any two devices ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- Direct control can turn a light off again after any time up to a day. Choose **Another time** under **After**. Before, there were nine times to choose from ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- A fan that follows a measurement can run on for a while: choose a time under **After that**. So it stops 10 minutes after the humidity is down, not at once ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- **Undo** brings back direct control that you removed. It is in the message at the bottom for a few seconds ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).

### Changed

- **Direct control** is easier to read. Each row has what starts it on the left and what it does on the right, without the name of the device whose page you are on. Lights that do the same after the same press share a row and change together. Below a sensor is its value now, and below a button when it was last pressed. A row also says if its light or its sensor has fallen silent ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- The dialog for direct control lists the lights to tick, so several take no more steps than one. What to do is a row of buttons, what can start it is sorted by device, and a line says what the choice for **And then** means. The dialog also says if a light already does something else after the same press, because the new entry takes its place ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
