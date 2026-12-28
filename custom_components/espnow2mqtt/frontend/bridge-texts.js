// What the bridge says in English, so that the page can translate it. A text that is not here, such as
// one of an older bridge, stays as it is. {1} stands for what differs. The names of errors have their
// own texts in words.js.

import { mark, sayKnown } from "./language.js";

// tools/translations.mjs looks if the code of the bridge still has them
export const BRIDGE_TEXTS = [
  // Why it can't use what a device sends: error.h and discovery.cpp
  mark`it is too large`,
  mark`a text is longer than 63 bytes`,
  mark`it has another version of espnow2mqtt than the bridge, update both`,
  mark`it was made with another key, so pair the device again`,
  mark`a key needs 1 to 32 characters from a-z, 0-9 and _`,
  mark`two entities have the same id`,
  mark`two entities have the same key`,
  mark`an event, a select, an effect, a mode or a preset needs options, and a thermostat needs modes`,
  mark`a number, a color temperature, a fan's speed or a target temperature needs a range that makes sense`,
  mark`the value does not fit the entity`,
  mark`it has a kind of entity that this version of the bridge doesn't know, update the bridge`,
  mark`it has something that this version of the bridge doesn't know, update the bridge`,
  mark`a key can't start with e2m_`,
  // Why an update failed: bridge_updates.cpp
  mark`The new firmware did not work, so the device went back to the old one`,
  mark`The device lost the connection {1} times in a row. Bring it closer to the bridge or to a relay and try again`,
  mark`The device refused it: {1}`,
  // Why a device refused an update: firmware.cpp
  mark`the description of the firmware is damaged`,
  mark`the firmware is for another product`,
  mark`its build number is not higher than the one of the device`,
  mark`it is not signed with the key that the device trusts`,
  mark`a part of the firmware is missing on the MQTT server, so install it again`,
  mark`the firmware on the MQTT server is damaged, so install it again`,
  mark`the device has no room for it. An ESP32 needs a partition table with two apps, and an ESP8266 needs as much free flash as the new firmware is big`,
  mark`the device can't write or start it`,
  mark`after an install over USB, an ESP8266 needs one reset. Press RST on the board, or unplug it and plug it in again. Then try again`,
  mark`the device gave a reason that this bridge doesn't know`,
  // Why the bridge refused a setting: components/espnow2mqtt
  mark`The bridge can't write to its flash`,
  mark`The bridge can't use its flash or its radio. Its log says why`,
  mark`The bridge could not start. Its log says why`,
  mark`The bridge can switch 4 pins at most`,
  mark`A pin can't be low and high at the same time`,
  mark`This chip has no pin with that number that the bridge can switch`,
  mark`The bridge uses this pin already, such as for its flash memory`,
  mark`The board's USB connector needs this pin`,
  mark`The board's serial port needs this pin`,
  mark`The board's BOOT button needs this pin`,
  mark`The LED's pin is in the bridge's YAML, so change it there`,
  mark`This chip can't control a color LED`,
  mark`The bridge can't control a color LED now. Its log says why`,
  mark`The connection to the bridge is not encrypted, so the backup key would not be safe`,
  mark`The backup key is in the bridge's YAML, so change it there`,
  mark`The backup key must be 32 bytes in base64`,
  mark`The bridge can't listen for Wi-Fi networks`,
  mark`The bridge is listening already`,
  mark`The bridge is waiting for a new device to pair`,
  mark`A device is getting an update`,
  mark`The bridge is getting an update`,
  mark`The bridge's firmware is too old for this`,
  // Why it couldn't use a login: mqtt_login.cpp
  mark`No answer from {1}. Check the address of the MQTT server`,
  mark`Can't reach an MQTT server at {1}, port {2}`,
  mark`The MQTT server refused the user name or the password`,
  mark`The MQTT server refused the connection, code {1}`,
  mark`The bridge can't save the login in its flash`,
  mark`The connection to the bridge is not encrypted yet. Try again in a minute`,
  mark`The bridge is still busy with the last login. Try again in a minute`,
  mark`The address, the user name or the password is too long`,
  mark`The bridge has too little memory to try the login. Restart it and try again`,
  mark`This firmware has its MQTT login in the YAML`,
  // Why the integration couldn't update a bridge on a USB cable: usb_update.py
  mark`The new firmware did not work, so the bridge went back to the old one`,
  mark`The download is damaged`,
  mark`There is no firmware for {1}`,
  mark`Can't download {1}: {2}`,
  mark`It takes too long`,
];

export const sayBridge = (text) => (text ? sayKnown(text, BRIDGE_TEXTS) : text);
