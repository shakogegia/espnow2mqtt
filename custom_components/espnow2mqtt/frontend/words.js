// What the ESP-NOW page says: its limits, its tables of texts, and how it writes times and values.
// The page itself is in espnow2mqtt-panel.js.

import { sleepCurrent } from "./boards.js";
import { html, nothing } from "./lit.js";

export const DOMAIN = "espnow2mqtt";
export const HOME = `/${DOMAIN}`;
export const DOCS = "https://shakogegia.github.io/espnow2mqtt";
export const PERMIT_JOIN_SECONDS = 120;
export const ANSWER_MS = 8000; // how long the bridge may take to open pairing
export const RECONNECT_MS = 30000; // how long the bridge may take to be back on MQTT after a short break
export const SHORT_BREAK_MS = 60000; // how long a bridge may be offline before the page worries
export const RETURN_MS = 7 * 86400000; // how long the page waits for devices after a replacement
export const RETURNED_MS = 3600000; // how long it says that they are all back
export const MISSING_NAMES = 4;
export const RESTART_MS = 180000; // how long the bridge may take to be back after an update
export const BACK_AFTER = 120000; // how long an ESP8266 may take to install a firmware and be back
export const PLACE_ANSWER_MS = 12000; // how long the bridge may take to say that it can help to find a place
export const PLACE_SILENT_MS = 4000; // it asks a device that is always on at least every 1.5 seconds
export const PLACE_READINGS = 40; // also in styles.js
export const PLACE_TWICE_SINCE = "0.38.0"; // the first version of a device that answers twice a second
export const PLACE_FAST_SINCE = "0.48.0"; // the same for four times
export const PLACE_WAYS_SINCE = "0.41.0"; // the first version of a bridge that can try a connection
export const SEARCH_FROM = 8; // devices
export const ACTIVITY_ROWS = 8;
export const LINK_ROWS = 6; // of direct control on the first page
export const LOW_BATTERY = 15; // percent, also in hub.py
export const HIGH_LOSS = 30; // percent, also in hub.py
// The first version of a bridge and of a relay that says how well the relay hears other devices
export const RELAY_SIGNAL_SINCE = "0.14.0";
export const FIRST_RELAY_SINCE = "0.21.0"; // on the last of two relays
export const DIRECT = "direct"; // the choice of a device that should use no relay
export const FIRST_RELAY_SIGNAL_SINCE = "0.29.0"; // on the bridge

export const icon = (name) => html`<ha-icon icon="mdi:${name}" aria-hidden="true"></ha-icon>`;

export const number = (value) => (typeof value === "number" ? value : null);

export function signal(rssi) {
  if (rssi >= -60) return { bars: 4, word: "Excellent", tone: "good" };
  if (rssi >= -70) return { bars: 3, word: "Good", tone: "good" };
  if (rssi >= -80) return { bars: 2, word: "Fair", tone: "warn" };
  return { bars: 1, word: "Weak", tone: "bad" };
}

// The same from the last checks of a device, for a relay that can't measure it
export function answering(share) {
  if (share >= 0.9) return { word: "Good", tone: "good" };
  if (share >= 0.7) return { word: "Fair", tone: "warn" };
  return { word: "Weak", tone: "bad" };
}

export function lossTone(loss) {
  if (loss < 5) return "";
  return loss < HIGH_LOSS ? "warn" : "bad";
}

export function batteryIcon(level) {
  if (level < 10) return "battery-alert-variant-outline";
  const step = Math.floor(level / 10) * 10;
  return step >= 100 ? "battery" : `battery-${step}`;
}

export function duration(seconds) {
  const units = [
    ["d", 86400],
    ["h", 3600],
    ["min", 60],
  ];
  const parts = [];
  let left = seconds;
  for (const [unit, size] of units) {
    if (left >= size) parts.push(`${Math.floor(left / size)} ${unit}`);
    left %= size;
  }
  return parts.slice(0, 2).join(" ") || "less than a minute";
}

export function ago(iso, now) {
  if (!iso) return "Not yet";
  const seconds = Math.max(0, (now - Date.parse(iso)) / 1000);
  if (seconds < 60) return "Just now";
  return `${duration(seconds).split(" ").slice(0, 2).join(" ")} ago`;
}

// The clock of a chip that sleeps isn't exact
const minutes = (seconds) => duration(Math.round(seconds / 60) * 60);

// How long a device on a battery is awake, and how often
export function awakeText({ awake_ms: ms, wakes_every: every }) {
  const seconds = `${Number((ms / 1000).toPrecision(2))} s`;
  if (!every) return `${seconds} each time`;
  return `${seconds} every ${every < 60 ? `${every} s` : minutes(every)}`;
}

// What kind of device it is, because nobody knows if it sleeps at this moment. Only one that woke from
// its sleep has said awake_ms. Without a timer, or as long as nobody knows it, it has no interval.
export function sleepText({ awake, awake_ms: ms, interval }) {
  if (awake || !ms) return "";
  if (!interval) return "Sleeps between reports";
  return `Sleeps, and reports about every ${minutes(interval)}`;
}

// Of the chip and its radio, in mA. The data sheets say 84 for an ESP32-C3 that listens, and
// most of the time that a device is awake, it does.
export const AWAKE_CURRENT = 100;
// Before its program starts and counts the time, the chip needs about 300 ms at a third of that
export const START_MS = 100;
// A lithium battery with its protection loses about this much of its capacity in a month at room
// temperature. docs/battery.md says where the number is from.
export const SELF_DISCHARGE = 0.03;
export const USABLE = 0.8; // the last part has a voltage that is too low
export const HOURS_PER_MONTH = 730;

// How long a full battery of a device lasts, and which parts of it go to the time awake and to deep
// sleep. The battery loses the rest by itself.
export function batteryLife({ awake_ms: awake, wakes_every: every, battery }) {
  if (!awake || !every || !battery) return null;
  const awakeCurrent = (AWAKE_CURRENT * (awake + START_MS)) / 1000 / every;
  const asleep = sleepCurrent(battery) / 1000;
  const lost = (battery.capacity * SELF_DISCHARGE) / HOURS_PER_MONTH;
  const all = awakeCurrent + asleep + lost;
  return { days: (battery.capacity * USABLE) / all / 24, awake: awakeCurrent / all, asleep: asleep / all };
}

// What helps most, and how much. Empty if that makes no difference that somebody can see
export function longerText(device) {
  const { days, awake, asleep } = batteryLife(device);
  const battery = { ...device.battery, board: undefined, sleep_current: sleepCurrent(device.battery) / 2 };
  const [change, other] =
    awake >= asleep
      ? ["If the device slept twice as long", { ...device, wakes_every: device.wakes_every * 2 }]
      : ["With a board that needs half as much in deep sleep", { ...device, battery }];
  const life = lifeText(batteryLife(other).days);
  return life === lifeText(days) ? "" : `${change}, a full battery would last ${life}.`;
}

export function lifeText(days) {
  const count = (n, unit) => `${n} ${unit}${n === 1 ? "" : "s"}`;
  if (days < 2) return `about ${count(Math.max(1, Math.round(days * 24)), "hour")}`;
  if (days < 60) return `about ${count(Math.round(days), "day")}`;
  return `about ${count(Math.round((days * 24) / HOURS_PER_MONTH), "month")}`;
}

// How long the rest of its battery lasts. Empty as long as nobody knows that
export function leftText(device, level) {
  const life = level === null ? null : batteryLife(device);
  return life ? `${lifeText((life.days * level) / 100)} left` : "";
}

export const capital = (text) => text.charAt(0).toUpperCase() + text.slice(1);

// How a phone sorts, where the column headings don't fit. The worst comes first.
export const SORTS = [
  ["name", "Name", false],
  ["signal", "Weak signal", false],
  ["loss", "Lost packets", true],
  ["battery", "Low battery", false],
  ["seen", "Last seen", false],
];

// Such as 0.12.0. Undefined for any other text
export const release = (text) => /^(\d+)\.(\d+)\.(\d+)$/.exec(text ?? "")?.slice(1).map(Number);
export const isNewer = (one, other) => {
  const [a, b] = [release(one), release(other)];
  const at = a && b ? a.findIndex((n, i) => n !== b[i]) : -1;
  return at >= 0 && a[at] > b[at];
};
// An ESP8266 copies new firmware over the old one
export const hasNoWayBack = ({ model }) => model.includes("ESP8266");

export const count = (number, noun) => `${number} ${noun}${number === 1 ? "" : "s"}`;

export const clock = (seconds) => `${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, "0")}`;

export const stopwatch = (seconds) => {
  if (seconds < 60) return count(seconds, "second");
  const rest = seconds % 60;
  return `${Math.floor(seconds / 60)} min${rest ? ` ${rest} s` : ""}`;
};

export const macWithColons = (mac) => mac.toUpperCase().match(/../g).join(":");

export const REFUSALS = {
  TooFarAway: "The device is too far away. Hold it within about a meter of the bridge.",
  TooManyDevices: "The bridge is full. Forget a device that you no longer use.",
  NoMemory: "The bridge has too little free memory for another device. Add another bridge for it.",
  AlreadyPaired: "The bridge has this device already. If it lost its key, forget it first.",
  BadVersion: "The device and the bridge have different versions of espnow2mqtt. Update both.",
  NeedsCode: "The device has a pairing code. Start again and enter it.",
  HasNoCode: "The device has no pairing code. Start again without one.",
  TooOldForCode:
    "The device has no pairing code, or its version of espnow2mqtt is from before 0.21.0 and too old for one. Start again without a code, or update the device first.",
  TooManyTries: "There were too many tries with a wrong pairing code. Check the code of the device, then start again.",
};

// Why a bridge on a USB cable isn't online
export const USB_PROBLEMS = {
  connecting: "Home Assistant is looking for the bridge on its USB port.",
  no_port: "Home Assistant can't open its USB port. Check the cable.",
  no_bridge:
    "The bridge doesn't answer on its USB port. Unplug it and plug it in again. If that doesn't help, install its firmware again.",
  other_version:
    "The bridge and Home Assistant's ESP-NOW integration don't fit together. Update both to the newest version.",
  broken: "The bridge can't start. Unplug it and plug it in again.",
  no_broker: "The bridge is there, but Home Assistant can't connect it to your MQTT broker.",
  connected: "The bridge is there. It should be online in a moment.",
  switching:
    "The bridge changes to Wi-Fi, which takes a few minutes. Leave it plugged in. If it can't get online, it uses its cable again.",
};
export const MQTT_SETTINGS = "/config/integrations/integration/mqtt";
export const ESPHOME_SETTINGS = "/config/integrations/integration/esphome";
export const SETTINGS = "/config/integrations/integration/espnow2mqtt";
// starter.py has the same ones
export const NEW_CHIPS = {
  esp32: "ESP32",
  esp32s2: "ESP32-S2",
  esp32s3: "ESP32-S3",
  esp32c2: "ESP32-C2",
  esp32c3: "ESP32-C3",
  esp32c5: "ESP32-C5",
  esp32c6: "ESP32-C6",
  esp32c61: "ESP32-C61",
  esp32s31: "ESP32-S31",
  esp8266: "ESP8266",
};
export const NO_EXAMPLES = ["esp8266", "esp32s31"];
// What a new device can be: the files in examples/esphome of the repo
export const EXAMPLES = {
  "On a battery": {
    "climate-sensor": "Temperature and humidity",
    "soil-moisture": "The moisture of a plant's soil",
    battery: "A door or a window",
    motion: "Motion",
    leak: "A water leak",
    presence: "A tag for your keys, bag or car",
    button: "A button",
  },
  "On mains power": {
    "pulse-meter": "An electricity meter",
    "tank-level": "How full a tank is",
    "room-presence": "Somebody in a room",
    light: "A light, such as an LED strip",
    cover: "A roller blind",
    timer: "Something that starts at a set time",
    thermostat: "A thermostat",
    "water-heater": "A water heater",
    fan: "A fan",
    humidifier: "A humidifier",
    infrared: "An infrared remote",
    radio: "A radio remote for 433 MHz",
    "tag-reader": "A reader for NFC cards",
    "state-display": "A display for states",
    "message-display": "A display for messages",
    "alarm-panel": "An alarm panel",
    siren: "A siren or a chime",
  },
};
// Home Assistant's own dialogs for a bridge on a USB cable
export const USB_STEPS = "config/config_entries/subentries/flow";
// Boards that switch between a built-in antenna and a socket. The pin is high for the socket, and
// the pins in low turn on the switch itself.
export const ANTENNA_BOARDS = [
  { name: "Seeed Studio XIAO ESP32-C6", low: [3], pin: 14 },
  { name: "Waveshare ESP32-C5-Zero", low: [], pin: 26 },
];
// Up to 13, where somebody can choose them. In the words of channels.py, more says if and why not.
export const channelGroups = (more, current) =>
  [
    ["Usually the best", [1, 6, 11]],
    ["Others", [2, 3, 4, 5, 7, 8, 9, 10]],
    ["Not allowed everywhere", [12, 13].filter((number) => more === "allowed" || number === current)],
  ].filter(([, channels]) => channels.length);
export const MORE_CHANNELS = {
  allowed: "Channels 12 and 13 are allowed in your country, but not in the US, for example. The page never suggests them.",
  country: "Channels 12 and 13 are not in the list, because Wi-Fi normally doesn't use them in your country.",
  no_country:
    "Channels 12 and 13 are not allowed everywhere. To choose them, first set your country under Settings > System > General.",
  old_bridge: "To choose channel 12 or 13, install the bridge's update first.",
};

// Why a USB bridge should use a channel, in the words of channels.py. old is the one that it uses now.
export const CHANNEL_REASONS = {
  works: (channel) => `Your devices get through well on channel ${channel}, so stay on it.`,
  similar: (channel) => `No channel is much quieter than ${channel}, so stay on it.`,
  quietest: (channel, old) => `Channel ${channel} is the quietest one here${channel === old ? ", so stay on it" : ""}.`,
  lossy: (channel, old) => `Many packets get lost on channel ${old}. Of the others, ${channel} is the quietest.`,
  silent: (channel, old) => `No device reaches the bridge on channel ${old}. Of the others, ${channel} is the quietest.`,
};

export const refusal = (error, bridgeHasUpdate = false) => {
  if (error === "BadVersion" && bridgeHasUpdate) {
    return "The device and the bridge have different versions of espnow2mqtt. Install the bridge's update, which is on this page, and then try again.";
  }
  return REFUSALS[error] ?? `The bridge refused the device${error ? `: ${error}` : ""}.`;
};

export const CALL_RESULTS = {
  ran: (action) => `ran ${action}`,
  asked: (action) => `asked to run ${action}`,
  refused: (action) => `wanted ${action}, which is not allowed`,
  failed: (action) => `ran ${action}, which failed. The log says why`,
  missing: (action) => `wanted ${action}, which doesn't exist here`,
  invalid: () => "sent an action that can't be used",
  blueprint: (action) => `asked for ${action}, which its automation handles`,
};

// A device fires an event with a call that has this in place of an action
export const EVENT_CALL = "homeassistant.event";
const EVENT_RESULTS = {
  ran: (event) => `fired the event ${event}`,
  asked: (event) => `asked to fire the event ${event}`,
  refused: (event) => `wanted to fire the event ${event}, which is not allowed`,
  failed: (event) => `wanted to fire the event ${event}, but a template in it failed. The log says why`,
  invalid: (event) => `wanted to fire ${event || "an event without a name"}. Only names like esphome.doorbell work`,
};

// What a link does, on a button and in a row. Then the same for the end of it
export const COMMANDS = {
  TOGGLE: ["Toggle", "Toggle", "Turn off again", "Off again"],
  ON: ["Turn on", "Turn on", "Turn off again", "Off again"],
  OFF: ["Turn off", "Turn off", "Turn on again", "On again"],
  OPEN: ["Open", "Open", "Close again", "Closed again"],
  CLOSE: ["Close", "Close", "Open again", "Open again"],
  STOP: ["Stop", "Stop"],
  BRIGHTER: ["Brighter", "Brighten"],
  DARKER: ["Darker", "Dim"],
  // "position=40", which has no word of its own
  POSITION: ["Set position", "Move"],
  // Of a blind: open, stop, close and stop, one with each press
  NEXT: ["One button", "Open, stop or close"],
};
// The bridge needs links_version 3 for a toggle with an end, and for NEXT
export const ONE_BUTTON_VERSION = 3;
// With 4, it says what it did, and does it for the page
export const RESULTS_VERSION = 4;
// With 5, it can look at something before it does it
export const ONLY_IF_VERSION = 5;

// What the bridge says when it could not do it, with the name of what it controls. "waits" is
// for a device that sleeps or is gone: most commands wait for it for a minute only.
export const LINK_FAILURES = {
  waits: (name) => `${name} was not listening, so this may have done nothing`,
  UnknownDevice: (name) => `The bridge no longer has ${name}, so this did nothing`,
  UnknownEntity: (name) => `${name} no longer has this control, so this did nothing`,
  unchecked: (name) => `${name} depends on something that the bridge no longer has, so this did nothing`,
  QueueFull: (name) => `Too much was waiting for ${name}, so this did nothing`,
};
export const linkFailure = (result, name) =>
  (LINK_FAILURES[result] ?? ((n) => `${n} could not do this, so it did nothing`))(name);
// The worst comes first
export const LINK_RESULTS = ["no_answer", "unknown", "failed", "waits", "unmet", "nothing", "ran", "back"];
export const resultRank = (result) =>
  LINK_RESULTS.includes(result) ? LINK_RESULTS.indexOf(result) : LINK_RESULTS.indexOf("failed");
export const isLinkFailure = (result) => resultRank(result) <= LINK_RESULTS.indexOf("waits");

export const plainLink = ({ source, trigger, when, target, control, command, only_if = "" }) => ({
  source, trigger, when, target, control, command, only_if,
});
// If one takes the place of the other, as in links.py: one that always runs would run with every
// other one, and two that need something else can share a place
export const samePlace = (a, b) =>
  ["source", "trigger", "when", "target", "control"].every((field) => a[field] === b[field]) &&
  (!a.only_if || !b.only_if || a.only_if === b.only_if);
export const DIMMING = ["BRIGHTER", "DARKER"];
export const LINK_DELAYS = [30, 60, 120, 300, 600, 900, 1800, 3600, 7200];
export const MAX_LINK_DELAY = 24 * 60 * 60; // seconds, also in links.py
export const LINK_UNITS = [
  [1, "seconds"],
  [60, "minutes"],
  [3600, "hours"],
];
export const PRESENCE = ["motion", "occupancy", "presence", "moving"];

// Where the time of a download went. Devices with an older firmware don't say it.
export const downloadReport = (a) => {
  const { storing, waiting, lost } = a;
  if (storing === undefined) return "";
  const waited = waiting ? `, and it waited ${waiting} s for data` : "";
  // The device stops counting there
  const times = lost === 1 ? "once" : lost >= 1023 ? "more than 1000 times" : `${lost} times`;
  const losses = lost ? `Packets got lost ${times}` : "No packets got lost";
  return ` The device spent ${storing} s on its flash${waited}. ${losses}.${delivery(a)}`;
};

// How the bridge sent the firmware, if it is new enough to say so. A device with a weak signal gets
// some of it in shorter packets or at the normal rate.
export const delivery = (a) => {
  const list = (counts) =>
    counts
      .filter(([count]) => count)
      .map(([count, name]) => `${count} ${name}`)
      .join(", ");
  const answers = list([
    [a.long_fast, "long and fast"],
    [a.long, "long"],
    [a.fast, "fast"],
    [a.normal, "normal"],
  ]);
  const again = a.again ? `, and ${a.again} of them again` : "";
  const relayed = a.relayed ? ` ${a.relayed} answers went through a relay.` : "";
  const packets = list([
    [a.mbit_11, "at 11 Mbit/s"],
    [a.mbit_5, "at 5.5 Mbit/s"],
    [a.mbit_1, "at 1 Mbit/s"],
    [a.unconfirmed, "not confirmed"],
  ]);
  const each = a.packet_us ? `, ${(a.packet_us / 1000).toFixed(1)} ms each` : "";
  return `${answers && ` Answers from the bridge: ${answers}${again}.${relayed}`}${packets && ` Packets: ${packets}${each}.`}`;
};

export const speed = ({ size, seconds }) => (size && seconds ? `, ${Math.round(size / 1000 / seconds)} KB/s` : "");

// Up to a day, and to the second: 90 is "1 min 30 s"
export const linkDelay = (seconds) => {
  if (seconds < 60) return `${seconds} seconds`;
  const parts = [
    [Math.floor(seconds / 3600), "h"],
    [Math.floor(seconds / 60) % 60, "min"],
    [seconds % 60, "s"],
  ];
  return parts
    .filter(([count]) => count)
    .map(([count, unit]) => `${count} ${unit}`)
    .join(" ");
};

// As Home Assistant writes it in English: 30% and 21 °C
export const withUnit = (value, unit) => (unit ? `${value}${unit === "%" ? "" : " "}${unit}` : `${value}`);

// A time that is not in the list, in the largest unit that fits it
export const ownDelay = (seconds) => {
  const sizes = LINK_UNITS.map(([size]) => size).reverse();
  const unit = (seconds && sizes.find((size) => seconds % size === 0)) || 60;
  return { own: true, unit, amount: seconds ? seconds / unit : undefined };
};

// A light counts its white in mireds. People know it in kelvin, in steps of 50
export const toKelvin = (mireds) => Math.round(1e6 / mireds / 50) * 50;

// "ON,brightness=51+300" is on with a fifth of its brightness, and off again after 300 seconds.
// A light can also get color_temp= or color=, a fan speed=, and a cover only position=
export const splitCommand = (text) => {
  const [, body, seconds] = /^(.+?)(?:\+(\d+))?$/.exec(text) ?? [, text];
  const parts = body.split(",");
  const command = parts[0].includes("=") ? "POSITION" : parts.shift();
  const values = Object.fromEntries(parts.map((part) => part.split("=")));
  const number = (value) => (value === undefined ? undefined : Number(value));
  return {
    command,
    percent: values.brightness === undefined ? undefined : Math.round(values.brightness / 2.55),
    kelvin: values.color_temp === undefined ? undefined : toKelvin(values.color_temp),
    color: values.color === undefined ? undefined : `#${values.color}`,
    speed: number(values.speed),
    position: number(values.position),
    seconds: seconds === undefined ? null : Number(seconds),
  };
};
export const joinCommand = ({ command, percent, mireds, color, speed, position, seconds }) => {
  if (command === "POSITION") return `position=${position}`;
  const values = [
    percent === undefined ? "" : `,brightness=${Math.max(1, Math.round(percent * 2.55))}`,
    mireds === undefined ? "" : `,color_temp=${mireds}`,
    color === undefined ? "" : `,color=${color.slice(1)}`,
    speed === undefined ? "" : `,speed=${speed}`,
  ];
  return command + values.join("") + (seconds === null ? "" : `+${seconds}`);
};

// "above 60 57" starts above 60 and is over below 57
export const splitLimits = (when) => {
  const [side, begin, end] = when.split(" ");
  return { side, begin: Number(begin), end: Number(end) };
};

// "time 22:00 06:00", "a10203040506 lux below 40" or "a10203040506 light on"
export const splitOnlyIf = (text) => {
  if (!text) return undefined;
  const [mac, key, how, limit] = text.split(" ");
  if (mac === "time") return { kind: "time", start: key, stop: how };
  if (limit === undefined) return { kind: "state", mac, key, is: how };
  return { kind: "value", mac, key, side: how, limit: Number(limit) };
};

// How far a value has to go back, so that one that swings around the limit switches only once
export const usualEnd = (side, begin, unit) => {
  const gap = unit === "°C" ? 1 : unit === "°F" ? 2 : unit === "%" ? 3 : Math.abs(begin) / 20;
  return Number((side === "above" ? begin - gap : begin + gap).toPrecision(6));
};

export const CALL_PROBLEMS = ["refused", "failed", "missing", "invalid"];

// Why a device started: what happened, and what to do if it wasn't meant to
export const STARTS = {
  power: [(name) => `${name} got power and started`],
  reset: [(name) => `${name} started after a reset`],
  restart: [(name) => `${name} restarted itself`],
  crash: [
    (name) => `${name} crashed and started again`,
    "If it happens again, connect it over USB. Its log says where it crashed.",
  ],
  watchdog: [
    (name) => `${name} hung and started again`,
    "Its program was stuck for too long, often in a sensor that doesn't answer.",
  ],
  brownout: [
    (name) => `${name} started again, because its voltage fell too low`,
    "Its battery or power supply is too weak for the moments when it sends.",
  ],
  other: [(name) => `${name} started again`],
};
// A device that starts like this again and again needs attention, for as long as it goes on
export const AGAIN = { crash: "It crashed", watchdog: "It hung", brownout: "Its voltage fell too low" };
export const AGAIN_TIMES = 3;
export const AGAIN_WHILE = 60 * 60 * 1000;

export const isProblem = (a) =>
  ["offline", "broker_gone", "refused", "quiet", "low_battery", "update_failed", "link_failed"].includes(a.type) ||
  (a.type === "started" && ["crash", "watchdog", "brownout"].includes(a.message)) ||
  a.type === "logged" ||
  (a.type === "call" && CALL_PROBLEMS.includes(a.result));

export const changes = (a) => a.times && `${a.times} changes since ${a.since}`;

// An icon, what happened, and sometimes what to do about it or how often
export const ACTIVITY = {
  online: ["check-network-outline", (a) => `${a.bridge} connected`],
  offline: [
    "close-network-outline",
    (a) => `${a.bridge} went offline`,
    () => "No device can report without it. Check its power and Wi-Fi.",
  ],
  broker_gone: [
    "lan-disconnect",
    () => "Home Assistant lost the MQTT broker",
    () => "Nothing arrives without it. It may only have restarted.",
  ],
  broker_back: ["lan-connect", () => "The MQTT broker is back"],
  restored: [
    "backup-restore",
    (a) => `${a.bridge} got its devices from the backup`,
    () => "They come back by themselves.",
  ],
  all_back: ["check-all", (a) => `${a.bridge === "Bridge" ? "All devices" : `All devices of ${a.bridge}`} are back`],
  quiet: [
    "clock-alert-outline",
    (a) => `${a.name} stopped reporting`,
    () => "Its battery can be empty, or it is out of range.",
  ],
  back: ["clock-check-outline", (a) => `${a.name} reports again, after ${duration(a.seconds)}`],
  started: [
    "restart",
    (a) => (STARTS[a.message] ?? STARTS.other)[0](a.name),
    (a) => [a.times && `${a.times} times since ${a.since}.`, STARTS[a.message]?.[1]].filter(Boolean).join(" "),
  ],
  logged: [
    "text-box-outline",
    (a) => `${a.name} has ${a.lines > 1 ? `${a.lines} warnings` : a.level === "error" ? "an error" : "a warning"} in its log`,
    () => "Its page shows what the device wrote.",
  ],
  low_battery: ["battery-alert-variant-outline", (a) => `${a.name} has a low battery${a.message ? `, ${a.message}%` : ""}`],
  updated: [
    "package-up",
    (a) => `${a.name} now runs ${a.detail}`,
    (a) => a.seconds && `The download took ${stopwatch(a.seconds)}${speed(a)}.${downloadReport(a)}`,
  ],
  update_failed: [
    "package-variant-remove",
    (a) => `${a.name} could not update to ${a.detail}`,
    (a) => `${a.message}.`,
  ],
  paired: ["link-variant", (a) => `${a.name ?? "A new device"} paired`],
  moved: ["swap-horizontal", (a) => `${a.name} moved to ${a.bridge}`],
  moved_back: [
    "swap-horizontal",
    (a) => `${a.name} went back to ${a.bridge}`,
    () => "It couldn't reach the other bridge.",
  ],
  refused: ["link-variant-off", (a) => refusal(a.message)],
  forgotten: ["delete-outline", (a) => `${a.name} was forgotten`],
  event: ["gesture-tap-button", (a) => `${a.name}: ${a.detail}, ${a.message}`],
  tag: ["nfc-variant", (a) => `${a.name}: ${a.detail} read a tag`],
  control: ["toggle-switch-outline", (a) => `${a.name}: ${a.detail}, ${a.state}`, changes],
  sensor: ["eye-outline", (a) => `${a.name}: ${a.detail}, ${a.state}`, changes],
  link_failed: [
    "lightbulb-alert-outline",
    (a) => linkFailure(a.message, `${a.name}: ${a.detail}`).replace(", so this", ", so direct control"),
    (a) => a.message === "waits" && "Most commands wait for it for a minute only.",
  ],
  call: [
    "play-circle-outline",
    (a) => {
      const fired = a.detail === EVENT_CALL && EVENT_RESULTS[a.result];
      if (fired) return `${a.name} ${fired(a.message)}`;
      const action = `${a.detail}${a.message ? ` on ${a.message}` : ""}`;
      return `${a.name} ${CALL_RESULTS[a.result](action)}`;
    },
  ],
};
