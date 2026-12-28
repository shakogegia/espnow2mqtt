// What the ESP-NOW page says: its limits, its tables of texts, and how it writes times and values.
// The page itself is in espnow2mqtt-panel.js.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import { say, mark, sayMarked, numberText } from "./language.js";
import { sayBridge } from "./bridge-texts.js";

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
  if (rssi >= -60) return { bars: 4, word: say`Excellent`, tone: "good" };
  if (rssi >= -70) return { bars: 3, word: say`Good`, tone: "good" };
  if (rssi >= -80) return { bars: 2, word: say`Fair`, tone: "warn" };
  return { bars: 1, word: say`Weak`, tone: "bad" };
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
  return durationParts(seconds).slice(0, 2).join(" ") || say`less than a minute`;
}

function durationParts(seconds) {
  const units = [
    [(n) => say`${n} d`, 86400],
    [(n) => say`${n} h`, 3600],
    [(n) => say`${n} min`, 60],
  ];
  const parts = [];
  let left = seconds;
  for (const [text, size] of units) {
    if (left >= size) parts.push(text(Math.floor(left / size)));
    left %= size;
  }
  return parts;
}

export function ago(iso, now) {
  if (!iso) return say`Not yet`;
  const seconds = Math.max(0, (now - Date.parse(iso)) / 1000);
  if (seconds < 60) return say`Just now`;
  return say`${durationParts(seconds)[0]} ago`;
}

// How long a device on a battery is awake, and how often
export function awakeText({ awake_ms: ms, wakes_every: every }) {
  const seconds = say`${numberText(Number((ms / 1000).toPrecision(2)))} s`;
  if (!every) return say`${seconds} each time`;
  return say`${seconds} every ${every < 60 ? say`${every} s` : duration(every)}`;
}

// Of the chip and its radio, in mA. The data sheets say 84 for an ESP32-C3 that listens, and
// most of the time that a device is awake, it does.
export const AWAKE_CURRENT = 100;
// Before its program starts and counts the time, the chip needs about 300 ms at a third of that
export const START_MS = 100;
// A lithium battery with its protection loses about this much of its capacity in a month
export const SELF_DISCHARGE = 0.04;
export const USABLE = 0.8; // the last part has a voltage that is too low
export const HOURS_PER_MONTH = 730;

// How long the battery of a device lasts, and how much of it the time awake takes
export function batteryLife({ awake_ms: awake, wakes_every, interval, battery }) {
  const every = wakes_every || interval;
  if (!awake || !every || !battery) return null;
  const awakeCurrent = (AWAKE_CURRENT * (awake + START_MS)) / 1000 / every;
  const sleepCurrent = battery.sleep_current / 1000;
  const lost = (battery.capacity * SELF_DISCHARGE) / HOURS_PER_MONTH;
  const hours = (battery.capacity * USABLE) / (awakeCurrent + sleepCurrent + lost);
  return { days: hours / 24, awake: awakeCurrent / (awakeCurrent + sleepCurrent) };
}

export function lifeText(days) {
  if (days < 2) {
    const hours = Math.max(1, Math.round(days * 24));
    return hours === 1 ? say`about 1 hour` : say`about ${hours} hours`;
  }
  if (days < 60) return say`about ${Math.round(days)} days`;
  return say`about ${Math.round((days * 24) / HOURS_PER_MONTH)} months`;
}

export const capital = (text) => text.charAt(0).toUpperCase() + text.slice(1);

// How a phone sorts, where the column headings don't fit. The worst comes first.
export const SORTS = [
  ["name", mark`Name`, false],
  ["signal", mark`Weak signal`, false],
  ["loss", mark`Lost packets`, true],
  ["battery", mark`Low battery`, false],
  ["seen", mark`Last seen`, false],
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

export const clock = (seconds) => `${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, "0")}`;

export const stopwatch = (seconds) => {
  if (seconds < 60) return seconds === 1 ? say`1 second` : say`${seconds} seconds`;
  const minutes = say`${Math.floor(seconds / 60)} min`;
  return seconds % 60 ? `${minutes} ${say`${seconds % 60} s`}` : minutes;
};

export const macWithColons = (mac) => mac.toUpperCase().match(/../g).join(":");

export const REFUSALS = {
  TooFarAway: mark`The device is too far away. Hold it within about a meter of the bridge.`,
  TooManyDevices: mark`The bridge is full. Forget a device that you no longer use.`,
  NoMemory: mark`The bridge has too little free memory for another device. Add another bridge for it.`,
  AlreadyPaired: mark`The bridge has this device already. If it lost its key, forget it first.`,
  BadVersion: mark`The device and the bridge have different versions of espnow2mqtt. Update both.`,
  NeedsCode: mark`The device has a pairing code. Start again and enter it.`,
  HasNoCode: mark`The device has no pairing code. Start again without one.`,
  TooOldForCode:
    mark`The device has no pairing code, or its version of espnow2mqtt is from before 0.21.0 and too old for one. Start again without a code, or update the device first.`,
  TooManyTries: mark`There were too many tries with a wrong pairing code. Check the code of the device, then start again.`,
};

// Why a bridge on a USB cable isn't online
export const USB_PROBLEMS = {
  connecting: mark`Home Assistant is looking for the bridge on its USB port.`,
  no_port: mark`Home Assistant can't open its USB port. Check the cable.`,
  no_bridge:
    mark`The bridge doesn't answer on its USB port. Unplug it and plug it in again. If that doesn't help, install its firmware again.`,
  other_version:
    mark`The bridge and Home Assistant's ESP-NOW integration don't fit together. Update both to the newest version.`,
  broken: mark`The bridge can't start. Unplug it and plug it in again.`,
  no_broker: mark`The bridge is there, but Home Assistant can't connect it to your MQTT broker.`,
  connected: mark`The bridge is there. It should be online in a moment.`,
  switching:
    mark`The bridge changes to Wi-Fi, which takes a few minutes. Leave it plugged in. If it can't get online, it uses its cable again.`,
};
export const MQTT_SETTINGS = "/config/integrations/integration/mqtt";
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
  [mark`On a battery`]: {
    "climate-sensor": mark`Temperature and humidity`,
    "soil-moisture": mark`The moisture of a plant's soil`,
    battery: mark`A door or a window`,
    motion: mark`Motion`,
    leak: mark`A water leak`,
    presence: mark`A tag for your keys, bag or car`,
    button: mark`A button`,
  },
  [mark`On mains power`]: {
    "pulse-meter": mark`An electricity meter`,
    "tank-level": mark`How full a tank is`,
    "room-presence": mark`Somebody in a room`,
    light: mark`A light, such as an LED strip`,
    cover: mark`A roller blind`,
    timer: mark`Something that starts at a set time`,
    thermostat: mark`A thermostat`,
    "water-heater": mark`A water heater`,
    fan: mark`A fan`,
    humidifier: mark`A humidifier`,
    infrared: mark`An infrared remote`,
    "tag-reader": mark`A reader for NFC cards`,
    "state-display": mark`A display for states`,
    "message-display": mark`A display for messages`,
    "alarm-panel": mark`An alarm panel`,
    siren: mark`A siren or a chime`,
  },
};
// Home Assistant's own dialogs for a bridge on a USB cable
export const USB_STEPS = "config/config_entries/subentries/flow";
// Boards that switch between a built-in antenna and a socket. The pin is high for the socket, and
// the pins in low turn on the switch itself.
export const ANTENNA_BOARDS = [
  { name: "Seeed Studio XIAO ESP32-C6", low: [3], pin: 14 }, // not translated
  { name: "Waveshare ESP32-C5-Zero", low: [], pin: 26 }, // not translated
];
export const CHANNELS = Array.from({ length: 11 }, (_, i) => i + 1);

// Why a USB bridge should use a channel, in the words of channels.py. old is the one that it uses now.
export const CHANNEL_REASONS = {
  works: (channel) => say`Your devices get through well on channel ${channel}, so stay on it.`,
  similar: (channel) => say`No channel is much quieter than ${channel}, so stay on it.`,
  quietest: (channel, old) =>
    channel === old
      ? say`Channel ${channel} is the quietest one here, so stay on it.`
      : say`Channel ${channel} is the quietest one here.`,
  lossy: (channel, old) => say`Many packets get lost on channel ${old}. Of the others, ${channel} is the quietest.`,
  silent: (channel, old) => say`No device reaches the bridge on channel ${old}. Of the others, ${channel} is the quietest.`,
};

export const refusal = (error, bridgeHasUpdate = false) => {
  if (error === "BadVersion" && bridgeHasUpdate) { // not translated
    return say`The device and the bridge have different versions of espnow2mqtt. Install the bridge's update, which is on this page, and then try again.`;
  }
  if (REFUSALS[error]) return sayMarked(REFUSALS[error]);
  return error ? say`The bridge refused the device: ${error}.` : say`The bridge refused the device.`;
};

export const CALL_RESULTS = {
  ran: (name, action) => say`${name} ran ${action}`,
  asked: (name, action) => say`${name} asked to run ${action}`,
  refused: (name, action) => say`${name} wanted ${action}, which is not allowed`,
  failed: (name, action) => say`${name} ran ${action}, which failed. The log says why`,
  missing: (name, action) => say`${name} wanted ${action}, which doesn't exist here`,
  invalid: (name) => say`${name} sent an action that can't be used`,
  blueprint: (name, action) => say`${name} asked for ${action}, which its automation handles`,
};

// A device fires an event with a call that has this in place of an action
export const EVENT_CALL = "homeassistant.event";
const EVENT_RESULTS = {
  ran: (name, event) => say`${name} fired the event ${event}`,
  asked: (name, event) => say`${name} asked to fire the event ${event}`,
  refused: (name, event) => say`${name} wanted to fire the event ${event}, which is not allowed`,
  failed: (name, event) =>
    say`${name} wanted to fire the event ${event}, but a template in it failed. The log says why`,
  invalid: (name, event) =>
    event
      ? say`${name} wanted to fire ${event}. Only names like esphome.doorbell work`
      : say`${name} wanted to fire an event without a name. Only names like esphome.doorbell work`,
};

// What a link does, on a button and in a row. Then the same for the end of it
export const COMMANDS = {
  TOGGLE: [mark`Toggle`, (what) => html`Toggle ${what}`, mark`Turn off again`, mark`Off again`],
  ON: [mark`Turn on`, (what) => html`Turn on ${what}`, mark`Turn off again`, mark`Off again`],
  OFF: [mark`Turn off`, (what) => html`Turn off ${what}`, mark`Turn on again`, mark`On again`],
  OPEN: [mark`Open`, (what) => html`Open ${what}`, mark`Close again`, mark`Closed again`],
  CLOSE: [mark`Close`, (what) => html`Close ${what}`, mark`Open again`, mark`Open again`],
  STOP: [mark`Stop`, (what) => html`Stop ${what}`],
  BRIGHTER: [mark`Brighter`, (what) => html`Brighten ${what}`],
  DARKER: [mark`Darker`, (what) => html`Dim ${what}`],
  // "position=40", which has no word of its own
  POSITION: [mark`Set position`, (what, position) => html`Move ${what} to ${position}%`],
  // Of a blind: open, stop, close and stop, one with each press
  NEXT: [mark`One button`, (what) => html`Open, stop or close ${what}`],
};
// The bridge needs links_version 3 for a toggle with an end, and for NEXT
export const ONE_BUTTON_VERSION = 3;
// With 4, it says what it did, and does it for the page
export const RESULTS_VERSION = 4;

// What the bridge says when it could not do it, with the name of what it controls, for the row of the
// link and for the activity. "waits" is for a device that sleeps or is gone: most commands wait for it
// for a minute only.
const LINK_FAILURES = {
  waits: [
    (name) => say`${name} was not listening, so this may have done nothing`,
    (name) => say`${name} was not listening, so direct control may have done nothing`,
  ],
  UnknownDevice: [
    (name) => say`The bridge no longer has ${name}, so this did nothing`,
    (name) => say`The bridge no longer has ${name}, so direct control did nothing`,
  ],
  UnknownEntity: [
    (name) => say`${name} no longer has this control, so this did nothing`,
    (name) => say`${name} no longer has this control, so direct control did nothing`,
  ],
  QueueFull: [
    (name) => say`Too much was waiting for ${name}, so this did nothing`,
    (name) => say`Too much was waiting for ${name}, so direct control did nothing`,
  ],
  other: [(name) => say`${name} could not do this, so it did nothing`],
};
export const linkFailure = (result, name) => (LINK_FAILURES[result] ?? LINK_FAILURES.other)[0](name);
const failureInActivity = (result, name) => (LINK_FAILURES[result] ?? LINK_FAILURES.other).at(-1)(name);
// The worst comes first
export const LINK_RESULTS = ["no_answer", "unknown", "failed", "waits", "nothing", "ran", "back"];
export const resultRank = (result) =>
  LINK_RESULTS.includes(result) ? LINK_RESULTS.indexOf(result) : LINK_RESULTS.indexOf("failed");
export const isLinkFailure = (result) => resultRank(result) <= LINK_RESULTS.indexOf("waits");

export const plainLink = ({ source, trigger, when, target, control, command }) => ({
  source, trigger, when, target, control, command,
});
export const DIMMING = ["BRIGHTER", "DARKER"];
export const LINK_DELAYS = [30, 60, 120, 300, 600, 900, 1800, 3600, 7200];
export const MAX_LINK_DELAY = 24 * 60 * 60; // seconds, also in links.py
export const LINK_UNITS = [
  [1, mark`Seconds`],
  [60, mark`Minutes`],
  [3600, mark`Hours`],
];
export const PRESENCE = ["motion", "occupancy", "presence", "moving"];

// Where the time of a download went. Devices with an older firmware don't say it.
export const downloadReport = (a) => {
  const { storing, waiting, lost } = a;
  if (storing === undefined) return "";
  const flash = waiting
    ? say`The device spent ${storing} s on its flash, and it waited ${waiting} s for data.`
    : say`The device spent ${storing} s on its flash.`;
  let losses = say`No packets got lost.`;
  if (lost === 1) losses = say`Packets got lost once.`;
  // The device stops counting there
  else if (lost >= 1023) losses = say`Packets got lost more than 1000 times.`;
  else if (lost) losses = say`Packets got lost ${lost} times.`;
  return ` ${flash} ${losses}${delivery(a)}`;
};

// How the bridge sent the firmware, if it is new enough to say so. A device with a weak signal gets
// some of it in shorter packets or at the normal rate.
export const delivery = (a) => {
  const list = (counts) =>
    counts
      .filter(([count]) => count)
      .map(([count, text]) => text(count))
      .join(", ");
  const answers = list([
    [a.long_fast, (n) => say`${n} long and fast`],
    [a.long, (n) => say`${n} long`],
    [a.fast, (n) => say`${n} fast`],
    [a.normal, (n) => say`${n} normal`],
  ]);
  const packets = list([
    [a.mbit_11, (n) => say`${n} at 11 Mbit/s`],
    [a.mbit_5, (n) => say`${n} at 5.5 Mbit/s`],
    [a.mbit_1, (n) => say`${n} at 1 Mbit/s`],
    [a.unconfirmed, (n) => say`${n} not confirmed`],
  ]);
  const said = [];
  if (answers) {
    said.push(
      a.again
        ? say`Answers from the bridge: ${answers}, and ${a.again} of them again.`
        : say`Answers from the bridge: ${answers}.`,
    );
    if (a.relayed) said.push(say`${a.relayed} answers went through a relay.`);
  }
  if (packets) {
    const each = a.packet_us && numberText(a.packet_us / 1000, 1);
    said.push(each ? say`Packets: ${packets}, ${each} ms each.` : say`Packets: ${packets}.`);
  }
  return said.map((text) => ` ${text}`).join("");
};

const downloadTime = ({ size, seconds }) =>
  size && seconds
    ? say`The download took ${stopwatch(seconds)}, ${Math.round(size / 1000 / seconds)} KB/s.`
    : say`The download took ${stopwatch(seconds)}.`;

// Up to a day, and to the second: 90 is "1 min 30 s"
export const linkDelay = (seconds) => {
  if (seconds < 60) return seconds === 1 ? say`1 second` : say`${seconds} seconds`;
  const parts = [
    [Math.floor(seconds / 3600), (n) => say`${n} h`],
    [Math.floor(seconds / 60) % 60, (n) => say`${n} min`],
    [seconds % 60, (n) => say`${n} s`],
  ];
  return parts
    .filter(([count]) => count)
    .map(([count, text]) => text(count))
    .join(" ");
};

// 30% in English, and 30 % in German
export const percentText = (value) => say`${value}%`;
export const withUnit = (value, unit) => {
  if (unit === "%") return percentText(value);
  return unit ? `${value} ${unit}` : `${value}`;
};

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

// How far a value has to go back, so that one that swings around the limit switches only once
export const usualEnd = (side, begin, unit) => {
  const gap = unit === "°C" ? 1 : unit === "°F" ? 2 : unit === "%" ? 3 : Math.abs(begin) / 20;
  return Number((side === "above" ? begin - gap : begin + gap).toPrecision(6));
};

export const CALL_PROBLEMS = ["refused", "failed", "missing", "invalid"];

// Why a device started: what happened, and what to do if it wasn't meant to
export const STARTS = {
  power: [(name) => say`${name} got power and started`],
  reset: [(name) => say`${name} started after a reset`],
  restart: [(name) => say`${name} restarted itself`],
  crash: [
    (name) => say`${name} crashed and started again`,
    () => say`If it happens again, connect it over USB. Its log says where it crashed.`,
  ],
  watchdog: [
    (name) => say`${name} hung and started again`,
    () => say`Its program was stuck for too long, often in a sensor that doesn't answer.`,
  ],
  brownout: [
    (name) => say`${name} started again, because its voltage fell too low`,
    () => say`Its battery or power supply is too weak for the moments when it sends.`,
  ],
  other: [(name) => say`${name} started again`],
};
// A device that starts like this again and again needs attention, for as long as it goes on
export const AGAIN = {
  crash: (times, since) => say`It crashed ${times} times since ${since}.`,
  watchdog: (times, since) => say`It hung ${times} times since ${since}.`,
  brownout: (times, since) => say`Its voltage fell too low ${times} times since ${since}.`,
};
export const AGAIN_TIMES = 3;
export const AGAIN_WHILE = 60 * 60 * 1000;

export const isProblem = (a) =>
  ["offline", "broker_gone", "refused", "quiet", "low_battery", "update_failed", "link_failed"].includes(a.type) ||
  (a.type === "started" && ["crash", "watchdog", "brownout"].includes(a.message)) ||
  a.type === "logged" ||
  (a.type === "call" && CALL_PROBLEMS.includes(a.result));

export const changes = (a) => a.times && say`${a.times} changes since ${a.since}`;

// An icon, what happened, and sometimes what to do about it or how often
export const ACTIVITY = {
  online: ["check-network-outline", (a) => say`${a.bridge} connected`],
  offline: [
    "close-network-outline",
    (a) => say`${a.bridge} went offline`,
    () => say`No device can report without it. Check its power and Wi-Fi.`,
  ],
  broker_gone: [
    "lan-disconnect",
    () => say`Home Assistant lost the MQTT broker`,
    () => say`Nothing arrives without it. It may only have restarted.`,
  ],
  broker_back: ["lan-connect", () => say`The MQTT broker is back`],
  restored: [
    "backup-restore",
    (a) => say`${a.bridge} got its devices from the backup`,
    () => say`They come back by themselves.`,
  ],
  all_back: ["check-all", (a) => (a.isOnlyBridge ? say`All devices are back` : say`All devices of ${a.bridge} are back`)],
  quiet: [
    "clock-alert-outline",
    (a) => say`${a.name} stopped reporting`,
    () => say`Its battery can be empty, or it is out of range.`,
  ],
  back: ["clock-check-outline", (a) => say`${a.name} reports again, after ${duration(a.seconds)}`],
  started: [
    "restart",
    (a) => (STARTS[a.message] ?? STARTS.other)[0](a.name),
    (a) => [a.times && say`${a.times} times since ${a.since}.`, STARTS[a.message]?.[1]?.()].filter(Boolean).join(" "),
  ],
  logged: [
    "text-box-outline",
    (a) => {
      if (a.lines > 1) return say`${a.name} has ${a.lines} warnings in its log`;
      return a.level === "error" ? say`${a.name} has an error in its log` : say`${a.name} has a warning in its log`;
    },
    () => say`Its page shows what the device wrote.`,
  ],
  low_battery: [
    "battery-alert-variant-outline",
    (a) =>
      a.message
        ? say`${a.name} has a low battery, ${percentText(a.message)}`
        : say`${a.name} has a low battery`,
  ],
  updated: [
    "package-up",
    (a) => say`${a.name} now runs ${a.detail}`,
    (a) => a.seconds && `${downloadTime(a)}${downloadReport(a)}`,
  ],
  update_failed: [
    "package-variant-remove",
    (a) => say`${a.name} could not update to ${a.detail}`,
    (a) => `${sayBridge(a.message)}.`,
  ],
  paired: ["link-variant", (a) => (a.name ? say`${a.name} paired` : say`A new device paired`)],
  moved: ["swap-horizontal", (a) => say`${a.name} moved to ${a.bridge}`],
  moved_back: [
    "swap-horizontal",
    (a) => say`${a.name} went back to ${a.bridge}`,
    () => say`It couldn't reach the other bridge.`,
  ],
  refused: ["link-variant-off", (a) => refusal(a.message)],
  forgotten: ["delete-outline", (a) => say`${a.name} was forgotten`],
  event: ["gesture-tap-button", (a) => `${a.name}: ${a.detail}, ${a.message}`],
  tag: ["nfc-variant", (a) => say`${a.name}: ${a.detail} read a tag`],
  control: ["toggle-switch-outline", (a) => `${a.name}: ${a.detail}, ${a.state}`, changes],
  sensor: ["eye-outline", (a) => `${a.name}: ${a.detail}, ${a.state}`, changes],
  link_failed: [
    "lightbulb-alert-outline",
    (a) => failureInActivity(a.message, `${a.name}: ${a.detail}`),
    (a) => a.message === "waits" && say`Most commands wait for it for a minute only.`,
  ],
  call: [
    "play-circle-outline",
    (a) => {
      const fired = a.detail === EVENT_CALL && EVENT_RESULTS[a.result];
      if (fired) return fired(a.name, a.message);
      const action = a.message ? say`${a.detail} on ${a.message}` : a.detail;
      return CALL_RESULTS[a.result](a.name, action);
    },
  ],
};
