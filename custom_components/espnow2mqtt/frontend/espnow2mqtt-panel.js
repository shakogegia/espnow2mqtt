// The ESP-NOW page. Home Assistant loads this file as it is, there is no build step.
// It gets its data from websocket.py and takes colors and sizes from Home Assistant's theme.

import { LitElement, css, html, nothing } from "./lit.js";

const DOMAIN = "espnow2mqtt";
const HOME = `/${DOMAIN}`;
const DOCS = "https://shakogegia.github.io/espnow2mqtt";
const PERMIT_JOIN_SECONDS = 120;
const ANSWER_MS = 8000; // how long the bridge may take to open pairing
const RECONNECT_MS = 30000; // how long the bridge may take to be back on MQTT after a short break
const SHORT_BREAK_MS = 60000; // how long a bridge may be offline before the page worries
const RETURN_MS = 7 * 86400000; // how long the page waits for devices after a replacement
const RETURNED_MS = 3600000; // how long it says that they are all back
const MISSING_NAMES = 4;
const RESTART_MS = 180000; // how long the bridge may take to be back after an update
const BACK_AFTER = 120000; // how long an ESP8266 may take to install a firmware and be back
const PLACE_ANSWER_MS = 12000; // how long the bridge may take to say that it can help to find a place
const PLACE_SILENT_MS = 4000; // it asks a device that is always on about once a second
const PLACE_READINGS = 24;
const SEARCH_FROM = 8; // devices
const ACTIVITY_ROWS = 8;
const LINK_ROWS = 6; // of direct control on the first page
const LOW_BATTERY = 15; // percent, also in hub.py
const HIGH_LOSS = 30; // percent, also in hub.py
// The first version of a bridge and of a relay that says how well the relay hears other devices
const RELAY_SIGNAL_SINCE = "0.14.0";
const FIRST_RELAY_SINCE = "0.21.0"; // on the last of two relays
const DIRECT = "direct"; // the choice of a device that should use no relay
const FIRST_RELAY_SIGNAL_SINCE = "0.29.0"; // on the bridge

const icon = (name) => html`<ha-icon icon="mdi:${name}" aria-hidden="true"></ha-icon>`;

const number = (value) => (typeof value === "number" ? value : null);

function signal(rssi) {
  if (rssi >= -60) return { bars: 4, word: "Excellent", tone: "good" };
  if (rssi >= -70) return { bars: 3, word: "Good", tone: "good" };
  if (rssi >= -80) return { bars: 2, word: "Fair", tone: "warn" };
  return { bars: 1, word: "Weak", tone: "bad" };
}

function lossTone(loss) {
  if (loss < 5) return "";
  return loss < HIGH_LOSS ? "warn" : "bad";
}

function batteryIcon(level) {
  if (level < 10) return "battery-alert-variant-outline";
  const step = Math.floor(level / 10) * 10;
  return step >= 100 ? "battery" : `battery-${step}`;
}

function duration(seconds) {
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

function ago(iso, now) {
  if (!iso) return "Not yet";
  const seconds = Math.max(0, (now - Date.parse(iso)) / 1000);
  if (seconds < 60) return "Just now";
  return `${duration(seconds).split(" ").slice(0, 2).join(" ")} ago`;
}

// How long a device on a battery is awake, and how often
function awakeText({ awake_ms: ms, wakes_every: every }) {
  const seconds = `${Number((ms / 1000).toPrecision(2))} s`;
  if (!every) return `${seconds} each time`;
  return `${seconds} every ${every < 60 ? `${every} s` : duration(every)}`;
}

// Of the chip and its radio, in mA. The data sheets say 84 for an ESP32-C3 that listens, and
// most of the time that a device is awake, it does.
const AWAKE_CURRENT = 100;
// Before its program starts and counts the time, the chip needs about 300 ms at a third of that
const START_MS = 100;
// A lithium battery with its protection loses about this much of its capacity in a month
const SELF_DISCHARGE = 0.04;
const USABLE = 0.8; // the last part has a voltage that is too low
const HOURS_PER_MONTH = 730;

// How long the battery of a device lasts, and how much of it the time awake takes
function batteryLife({ awake_ms: awake, wakes_every, interval, battery }) {
  const every = wakes_every || interval;
  if (!awake || !every || !battery) return null;
  const awakeCurrent = (AWAKE_CURRENT * (awake + START_MS)) / 1000 / every;
  const sleepCurrent = battery.sleep_current / 1000;
  const lost = (battery.capacity * SELF_DISCHARGE) / HOURS_PER_MONTH;
  const hours = (battery.capacity * USABLE) / (awakeCurrent + sleepCurrent + lost);
  return { days: hours / 24, awake: awakeCurrent / (awakeCurrent + sleepCurrent) };
}

function lifeText(days) {
  const count = (n, unit) => `${n} ${unit}${n === 1 ? "" : "s"}`;
  if (days < 2) return `about ${count(Math.max(1, Math.round(days * 24)), "hour")}`;
  if (days < 60) return `about ${count(Math.round(days), "day")}`;
  return `about ${count(Math.round((days * 24) / HOURS_PER_MONTH), "month")}`;
}

const capital = (text) => text.charAt(0).toUpperCase() + text.slice(1);

// How a phone sorts, where the column headings don't fit. The worst comes first.
const SORTS = [
  ["name", "Name", false],
  ["signal", "Weak signal", false],
  ["loss", "Lost packets", true],
  ["battery", "Low battery", false],
  ["seen", "Last seen", false],
];

// Such as 0.12.0. Undefined for any other text
const release = (text) => /^(\d+)\.(\d+)\.(\d+)$/.exec(text ?? "")?.slice(1).map(Number);
const isNewer = (one, other) => {
  const [a, b] = [release(one), release(other)];
  const at = a && b ? a.findIndex((n, i) => n !== b[i]) : -1;
  return at >= 0 && a[at] > b[at];
};
// An ESP8266 copies new firmware over the old one
const hasNoWayBack = ({ model }) => model.includes("ESP8266");

const count = (number, noun) => `${number} ${noun}${number === 1 ? "" : "s"}`;

const clock = (seconds) => `${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, "0")}`;

const stopwatch = (seconds) => {
  if (seconds < 60) return count(seconds, "second");
  const rest = seconds % 60;
  return `${Math.floor(seconds / 60)} min${rest ? ` ${rest} s` : ""}`;
};

const macWithColons = (mac) => mac.toUpperCase().match(/../g).join(":");

const REFUSALS = {
  TooFarAway: "The device is too far away. Hold it within about a meter of the bridge.",
  TooManyDevices: "The bridge is full. Forget a device that you no longer use.",
  AlreadyPaired: "The bridge has this device already. If it lost its key, forget it first.",
  BadVersion: "The device and the bridge have different versions of espnow2mqtt. Update both.",
  NeedsCode: "The device has a pairing code. Start again and enter it.",
  HasNoCode: "The device has no pairing code. Start again without one.",
  TooOldForCode:
    "The device has no pairing code, or its version of espnow2mqtt is from before 0.21.0 and too old for one. Start again without a code, or update the device first.",
  TooManyTries: "There were too many tries with a wrong pairing code. Check the code of the device, then start again.",
};

// Why a bridge on a USB cable isn't online
const USB_PROBLEMS = {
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
const SETTINGS = "/config/integrations/integration/espnow2mqtt";
// starter.py has the same ones
const NEW_CHIPS = {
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
const NO_EXAMPLES = ["esp8266", "esp32s31"];
// What a new device can be: the files in examples/esphome of the repo
const EXAMPLES = {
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
    "tag-reader": "A reader for NFC cards",
    "state-display": "A display for states",
    "message-display": "A display for messages",
    "alarm-panel": "An alarm panel",
    siren: "A siren or a chime",
  },
};
// Home Assistant's own dialogs for a bridge on a USB cable
const USB_STEPS = "config/config_entries/subentries/flow";
// Boards that switch between a built-in antenna and a socket. The pin is high for the socket, and
// the pins in low turn on the switch itself.
const ANTENNA_BOARDS = [
  { name: "Seeed Studio XIAO ESP32-C6", low: [3], pin: 14 },
  { name: "Waveshare ESP32-C5-Zero", low: [], pin: 26 },
];
const CHANNELS = Array.from({ length: 11 }, (_, i) => i + 1);

// Why a USB bridge should use a channel, in the words of channels.py. old is the one that it uses now.
const CHANNEL_REASONS = {
  works: (channel) => `Your devices get through well on channel ${channel}, so stay on it.`,
  similar: (channel) => `No channel is much quieter than ${channel}, so stay on it.`,
  quietest: (channel, old) => `Channel ${channel} is the quietest one here${channel === old ? ", so stay on it" : ""}.`,
  lossy: (channel, old) => `Many packets get lost on channel ${old}. Of the others, ${channel} is the quietest.`,
  silent: (channel, old) => `No device reaches the bridge on channel ${old}. Of the others, ${channel} is the quietest.`,
};

const refusal = (error, bridgeHasUpdate = false) => {
  if (error === "BadVersion" && bridgeHasUpdate) {
    return "The device and the bridge have different versions of espnow2mqtt. Install the bridge's update, which is on this page, and then try again.";
  }
  return REFUSALS[error] ?? `The bridge refused the device${error ? `: ${error}` : ""}.`;
};

const CALL_RESULTS = {
  ran: (action) => `ran ${action}`,
  asked: (action) => `asked to run ${action}`,
  refused: (action) => `wanted ${action}, which is not allowed`,
  failed: (action) => `ran ${action}, which failed. The log says why`,
  missing: (action) => `wanted ${action}, which doesn't exist here`,
  invalid: () => "sent an action that can't be used",
  blueprint: (action) => `asked for ${action}, which its automation handles`,
};

// What a link does, on a button and in a row. Then the same for the end of it
const COMMANDS = {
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
const ONE_BUTTON_VERSION = 3;
// With 4, it says what it did, and does it for the page
const RESULTS_VERSION = 4;

// What the bridge says when it could not do it, with the name of what it controls. "waits" is
// for a device that sleeps or is gone: most commands wait for it for a minute only.
const LINK_FAILURES = {
  waits: (name) => `${name} was not listening, so this may have done nothing`,
  UnknownDevice: (name) => `The bridge no longer has ${name}, so this did nothing`,
  UnknownEntity: (name) => `${name} no longer has this control, so this did nothing`,
  QueueFull: (name) => `Too much was waiting for ${name}, so this did nothing`,
};
const linkFailure = (result, name) =>
  (LINK_FAILURES[result] ?? ((n) => `${n} could not do this, so it did nothing`))(name);
// The worst comes first
const LINK_RESULTS = ["no_answer", "unknown", "failed", "waits", "nothing", "ran", "back"];
const resultRank = (result) =>
  LINK_RESULTS.includes(result) ? LINK_RESULTS.indexOf(result) : LINK_RESULTS.indexOf("failed");
const isLinkFailure = (result) => resultRank(result) <= LINK_RESULTS.indexOf("waits");

const plainLink = ({ source, trigger, when, target, control, command }) => ({
  source, trigger, when, target, control, command,
});
const DIMMING = ["BRIGHTER", "DARKER"];
const LINK_DELAYS = [30, 60, 120, 300, 600, 900, 1800, 3600, 7200];
const MAX_LINK_DELAY = 24 * 60 * 60; // seconds, also in links.py
const LINK_UNITS = [
  [1, "seconds"],
  [60, "minutes"],
  [3600, "hours"],
];
const PRESENCE = ["motion", "occupancy", "presence", "moving"];

// Where the time of a download went. Devices with an older firmware don't say it.
const downloadReport = (a) => {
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
const delivery = (a) => {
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

const speed = ({ size, seconds }) => (size && seconds ? `, ${Math.round(size / 1000 / seconds)} KB/s` : "");

// Up to a day, and to the second: 90 is "1 min 30 s"
const linkDelay = (seconds) => {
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
const withUnit = (value, unit) => (unit ? `${value}${unit === "%" ? "" : " "}${unit}` : `${value}`);

// A time that is not in the list, in the largest unit that fits it
const ownDelay = (seconds) => {
  const sizes = LINK_UNITS.map(([size]) => size).reverse();
  const unit = (seconds && sizes.find((size) => seconds % size === 0)) || 60;
  return { own: true, unit, amount: seconds ? seconds / unit : undefined };
};

// A light counts its white in mireds. People know it in kelvin, in steps of 50
const toKelvin = (mireds) => Math.round(1e6 / mireds / 50) * 50;

// "ON,brightness=51+300" is on with a fifth of its brightness, and off again after 300 seconds.
// A light can also get color_temp= or color=, a fan speed=, and a cover only position=
const splitCommand = (text) => {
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
const joinCommand = ({ command, percent, mireds, color, speed, position, seconds }) => {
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
const splitLimits = (when) => {
  const [side, begin, end] = when.split(" ");
  return { side, begin: Number(begin), end: Number(end) };
};

// How far a value has to go back, so that one that swings around the limit switches only once
const usualEnd = (side, begin, unit) => {
  const gap = unit === "°C" ? 1 : unit === "°F" ? 2 : unit === "%" ? 3 : Math.abs(begin) / 20;
  return Number((side === "above" ? begin - gap : begin + gap).toPrecision(6));
};

const CALL_PROBLEMS = ["refused", "failed", "missing", "invalid"];

// Why a device started: what happened, and what to do if it wasn't meant to
const STARTS = {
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
const AGAIN = { crash: "It crashed", watchdog: "It hung", brownout: "Its voltage fell too low" };
const AGAIN_TIMES = 3;
const AGAIN_WHILE = 60 * 60 * 1000;

const isProblem = (a) =>
  ["offline", "refused", "quiet", "low_battery", "update_failed", "link_failed"].includes(a.type) ||
  (a.type === "started" && ["crash", "watchdog", "brownout"].includes(a.message)) ||
  a.type === "logged" ||
  (a.type === "call" && CALL_PROBLEMS.includes(a.result));

const changes = (a) => a.times && `${a.times} changes since ${a.since}`;

// An icon, what happened, and sometimes what to do about it or how often
const ACTIVITY = {
  online: ["check-network-outline", (a) => `${a.bridge} connected`],
  offline: [
    "close-network-outline",
    (a) => `${a.bridge} went offline`,
    () => "No device can report without it. Check its power and Wi-Fi.",
  ],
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
    (a) => `${a.name} has ${a.level === "error" ? "an error" : "a warning"} in its log`,
    (a) => `${a.message}${a.times ? ` (${a.times} times since ${a.since})` : ""}`,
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
      const action = `${a.detail}${a.message ? ` on ${a.message}` : ""}`;
      return `${a.name} ${CALL_RESULTS[a.result](action)}`;
    },
  ],
};

class Espnow2MqttPanel extends LitElement {
  static properties = {
    hass: { attribute: false },
    narrow: { type: Boolean },
    route: { attribute: false },
    panel: { attribute: false },
    _data: { state: true },
    _error: { state: true },
    _dialog: { state: true },
    _query: { state: true },
    _sort: { state: true },
    _view: { state: true },
    _allActivity: { state: true },
    _allLinks: { state: true },
    _onlyProblems: { state: true },
    _now: { state: true },
    _found: { state: true },
    _bridgesUpdating: { state: true },
    _checking: { state: true },
    _trying: { state: true },
    _upload: { state: true },
    _buildError: { state: true },
    _dragging: { state: true },
  };

  constructor() {
    super();
    this._query = "";
    this._sort = { by: "name", down: false };
    this._view = "list";
    this._now = Date.now();
    this._found = {};
    this._received = 0;
    this._closed = 0; // how many dialogs so far
  }

  connectedCallback() {
    super.connectedCallback();
    this._ticker = setInterval(() => this._tick(), 1000);
    if (this.hass) this._subscribe();
  }

  disconnectedCallback() {
    super.disconnectedCallback();
    clearInterval(this._ticker);
    this._stopPlace();
    for (const subscription of [this._unsubscribe, this._unsubscribeFlows]) {
      subscription?.then((stop) => stop()).catch(() => {});
    }
    this._unsubscribe = this._unsubscribeFlows = undefined;
  }

  willUpdate(changed) {
    if (changed.has("hass") && this.isConnected) this._subscribe();
    const from = changed.get("route")?.path;
    // Before the new page is there, because a shorter one moves the window by itself
    if (from !== undefined && this._macIn(from) === undefined) this._listAt = window.scrollY;
  }

  updated(changed) {
    const dialog = this.renderRoot.querySelector("dialog");
    if (dialog && !dialog.open) dialog.showModal();
    // Home Assistant leaves the window where it was
    const from = changed.get("route")?.path;
    const mac = this._macIn(this.route?.path);
    if (from !== undefined && this._macIn(from) !== mac) {
      window.scrollTo(0, mac === undefined ? (this._listAt ?? 0) : 0);
      this._follows = undefined;
    }
    // The button for it can be far below on a phone
    const progress = this._follows === mac && this.renderRoot.querySelector(".progress");
    if (progress) {
      progress.scrollIntoView({ block: "nearest", behavior: "smooth" });
      this._follows = undefined;
    }
  }

  // The device whose page has this path
  _macIn(path) {
    return path?.match(/^\/device\/([0-9a-f]{12})/)?.[1];
  }

  _subscribe() {
    if (this._unsubscribe) return;
    // The connection subscribes again by itself after Home Assistant restarts
    this._unsubscribe = this.hass.connection.subscribeMessage((data) => this._receive(data), {
      type: `${DOMAIN}/subscribe`,
    });
    this._unsubscribe.catch((error) => {
      this._error = error.message;
    });
    this._unsubscribeFlows = this.hass.connection.subscribeMessage(
      (changes) => this._receiveFlows(changes),
      { type: "config_entries/flow/subscribe" },
    );
    this._unsubscribeFlows.catch(() => {}); // the settings show them, too
  }

  // The bridges that Home Assistant has found on the network, and that nobody has added
  _receiveFlows(changes) {
    const found = { ...this._found };
    for (const { type, flow_id: id, flow } of changes) {
      if (type === "removed") delete found[id];
      else if (flow?.handler === DOMAIN && flow.context.source === "zeroconf") {
        const { title_placeholders: names, unique_id: mac } = flow.context;
        found[id] = { name: names?.name ?? "ESP-NOW Bridge", mac: mac?.replaceAll(":", "") };
      }
    }
    this._found = found;
  }

  _receive(data) {
    this._data = data;
    this._received = Date.now();
    this._now = this._received;
    this._error = undefined;
    if (this._dialog?.kind !== "pair") return;
    const status = this._bridge(this._dialog.bridge)?.pairing.status;
    if (status === "open") this._dialog = { ...this._dialog, phase: "open", error: undefined };
    else if (this._dialog.phase === "open") this._dialog = { ...this._dialog, phase: "result" };
  }

  _tick() {
    const pairing = this._data?.bridges?.some((b) => b.pairing.status === "open");
    // The other times on the page only show minutes
    const live = pairing || this._dialog?.kind === "place";
    if (live || Date.now() - this._now >= 20000) this._now = Date.now();
  }

  // Data

  _call(type, message = {}) {
    return this.hass.callWS({ type: `${DOMAIN}/${type}`, ...message });
  }

  _bridge(name) {
    return this._data.bridges.find((b) => b.name === name);
  }

  _name(device) {
    return this.hass.devices[device.device_id]?.name_by_user || device.name;
  }

  _bridgeOwnName(bridge) {
    return this.hass.devices[bridge.device_id]?.name_by_user || bridge.title;
  }

  // Every bridge has the same name until someone changes it, so then part of the address helps
  _bridgeName(bridge) {
    const name = this._bridgeOwnName(bridge);
    const same = this._data.bridges.filter((b) => this._bridgeOwnName(b) === name).length > 1;
    return same && bridge.mac ? `${name} ${bridge.mac.slice(-6).toUpperCase()}` : name;
  }

  _area(device) {
    return this.hass.areas[this.hass.devices[device.device_id]?.area_id]?.name;
  }

  _battery(device) {
    const entity = device.entities.find(
      (e) => e.device_class === "battery" && e.platform === "sensor" && e.entity_id,
    );
    const level = parseFloat(this.hass.states[entity?.entity_id]?.state);
    return Number.isFinite(level) ? Math.round(level) : null;
  }

  // A binary sensor only says if the battery is low
  _isBatteryLow(device) {
    const level = this._battery(device);
    if (level !== null) return level < LOW_BATTERY;
    return device.entities.some(
      (e) =>
        e.device_class === "battery" &&
        e.platform === "binary_sensor" &&
        this.hass.states[e.entity_id]?.state === "on",
    );
  }

  // Without its bridge, nobody can hear a device
  _isQuiet(device) {
    return device.quiet && Boolean(this._bridge(device.bridge)?.online);
  }

  // Then its relay is the likely cause
  _isBehindQuiet(device) {
    const relay = this._relay(device);
    if (!relay || relay.relay === device.mac) return false;
    return this._isQuiet(device) && this._isQuiet(relay);
  }

  _relay(device) {
    return device.relay && this._data.devices.find((d) => d.mac === device.relay);
  }

  // The name of the relay that a device uses, if it uses one
  _via(device) {
    const relay = this._relay(device);
    if (relay) return this._name(relay);
    return device.route && device.route !== "Bridge" ? device.route : undefined;
  }

  // The name of the relay before that one, if there are two and the last one said it
  _firstRelay(device) {
    const first =
      device.relays > 1 && this._data.devices.find((d) => d.mac === device.first_relay);
    return first ? this._name(first) : undefined;
  }

  // The whole way for people
  _viaText(device) {
    const via = this._via(device);
    if (!via || !(device.relays > 1)) return via;
    const first = this._firstRelay(device);
    return first ? `${first}, then ${via}` : `${via} (${device.relays} relays)`;
  }

  // The relay that hears the device itself: the only one, or the first one of two. If the last one
  // hasn't said which that is, there is no name.
  _nextRelay(device) {
    return device.relays > 1 ? this._firstRelay(device) : this._via(device);
  }

  // How well its next radio hears a device: the bridge, or the relay that it uses
  _rssi(device) {
    return this._via(device) ? (device.relay_rssi ?? null) : device.rssi;
  }

  // Why nobody knows how well a relay hears the devices behind it. what is one or all of them.
  _whyNoSignal(device, what) {
    const via = this._nextRelay(device);
    if (!via) {
      return `The bridge doesn't know yet which relay is before ${this._via(device)}. That can take a few reports, and ${this._via(device)} needs espnow2mqtt ${FIRST_RELAY_SINCE} or later.`;
    }
    const mac = device.relays > 1 ? device.first_relay : device.relay;
    const relay = this._data.devices.find((d) => d.mac === mac);
    const bridge = this._bridge(device.bridge);
    if (relay?.model.includes("ESP8266")) {
      return `${via} is an ESP8266, which can't measure how well it hears ${what}.`;
    }
    const since = device.relays > 1 ? FIRST_RELAY_SIGNAL_SINCE : RELAY_SIGNAL_SINCE;
    const isOld = (version, first) => !version || isNewer(first, version);
    const old = [
      bridge && isOld(bridge.health.version, since) && this._bridgeName(bridge),
      relay && isOld(relay.library, RELAY_SIGNAL_SINCE) && via,
    ].filter(Boolean);
    return old.length
      ? `To see how well ${via} hears ${what}, update ${old.join(" and ")} to espnow2mqtt ${since} or later.`
      : `${via} hasn't said yet how well it hears ${what}. That can take a few reports.`;
  }

  // The relays that a device can use: those that pass something on, or could
  _relaysFor(device) {
    const { devices } = this._data;
    const used = new Set(devices.flatMap((d) => [d.relay, d.first_relay]));
    return this._byName(
      devices.filter(
        (d) =>
          d !== device &&
          d.bridge === device.bridge &&
          (d.is_relay || used.has(d.mac) || d.mac === device.connection),
      ),
    );
  }

  // What the user chose, or how it is without that
  _connectionText(device) {
    if (!device.connection) return "Automatic";
    if (device.connection === DIRECT) return "Straight to the bridge";
    return `Through ${this._name(this._data.devices.find((d) => d.mac === device.connection))}`;
  }

  _lossAdvice(device, via) {
    const rssi = this._rssi(device);
    const isGood = rssi !== null && signal(rssi).tone === "good";
    if (via) {
      const near = this._nextRelay(device) ?? via;
      const isRelayGood = device.rssi !== null && signal(device.rssi).tone === "good";
      if (rssi === null || isGood === isRelayGood) {
        return `Move it closer to ${near}, or ${via} closer to the bridge.`;
      }
      return isGood ? `Move ${via} closer to the bridge.` : `Move it closer to ${near}.`;
    }
    if (!isGood) return "Move it closer to the bridge, or put a relay in between.";
    const near = "Its signal is good, so the distance is not the cause.";
    // Only firmware that is newer than that says its version of espnow2mqtt
    return device.model.includes("ESP8266") && !device.library
      ? `${near} Firmware with espnow2mqtt before 0.6.0 loses about half of them on an ESP8266, so update it if yours is older.`
      : `${near} It can be other Wi-Fi traffic on the same channel. Try another channel ${
          this._bridge(device.bridge)?.can_set_channel ? "in the settings of the bridge" : "on the router"
        }.`;
  }

  // What is wrong with a device, each with an icon and what to do about it
  _problems(device) {
    const problems = [];
    const via = this._via(device);
    const isQuiet = this._isQuiet(device);
    if (isQuiet) {
      // Its entities can be unavailable, so the battery is also what the integration remembers
      const silence = duration((this._now - Date.parse(device.last_seen)) / 1000);
      const behind = this._data.devices.filter((d) => d.relay === device.mac).length;
      let advice = "Check its power or battery, and if it is still in range.";
      if (this._isBehindQuiet(device)) {
        advice = `It connects through ${via}, which is silent too, so check that one first.`;
      } else if (behind) {
        advice = `${count(behind, "device")} connected through it. Check its power.`;
      } else if (this._isBatteryLow(device) || device.low_battery) {
        advice = "Its battery was low, so it is probably empty. Replace or charge it.";
      }
      const texts = [
        `No report for ${silence}.`,
        device.expire_after
          ? `It should report at least every ${duration(device.expire_after)}.`
          : device.interval && !device.awake && `Before that, it reported every ${duration(device.interval)}.`,
        advice,
      ];
      problems.push({ symbol: "clock-alert-outline", tone: "warn", text: texts.filter(Boolean).join(" ") });
    }
    if (!isQuiet && device.connection && device.choice_failed) {
      const isDirect = device.connection === DIRECT;
      const way = isDirect ? "without a relay" : this._connectionText(device).replace("Through", "through");
      problems.push({
        symbol: "transit-connection-variant",
        tone: "warn",
        text: `It doesn't reach the bridge ${way}, so it uses another way for now. The bridge tries again by itself.`,
      });
    }
    if (!isQuiet && this._isBatteryLow(device)) {
      const battery = this._battery(device);
      problems.push({
        symbol: "battery-alert-variant-outline",
        tone: "bad",
        text: `${battery === null ? "The battery is low." : `The battery is at ${battery}%.`} Replace or charge it soon.`,
      });
    }
    if (device.lossy && !isQuiet) {
      const rssi = this._rssi(device);
      const isWeak = rssi !== null && signal(rssi).word === "Weak";
      problems.push({
        symbol: "signal-off",
        tone: "warn",
        text: `${isWeak ? "Its signal is weak, and " : ""}${device.loss}% of its packets get lost. ${this._lossAdvice(device, via)}`,
      });
    }
    const starts = this._startsAgain(device);
    if (starts) {
      problems.push({
        symbol: "restart-alert",
        tone: "bad",
        text: `${AGAIN[starts.message]} ${starts.times} times since ${this._when(starts.since)}. ${STARTS[starts.message][1]}`,
      });
    }
    if (device.update?.problem && this._waitsForInstall(device)) {
      problems.push({
        symbol: "package-variant-remove",
        tone: "warn",
        text: `The update to ${this._version(device.update.latest)} failed. ${device.update.problem}.`,
        update: true,
      });
    }
    return problems;
  }

  // The line of the activity for a device that crashed again and again, and not long ago
  _startsAgain(device) {
    const last = this._data.activity.findLast((a) => a.mac === device.mac && a.type === "started");
    const isLoop = last && last.message in AGAIN && last.times >= AGAIN_TIMES;
    return isLoop && this._now - Date.parse(last.time) < AGAIN_WHILE ? last : null;
  }

  // ESPHome numbers a build by its time if the YAML has no number, and a date is easier to read
  _version(text) {
    return text.replace(/build (\d{10})\b/, (_, time) => `build from ${this._when(time * 1000)}`);
  }

  _hasUpdate({ update }) {
    return Boolean(update) && (update.in_progress || update.latest !== update.installed);
  }

  // Whether a new firmware gets to the device without another click: from ESPHome or from a file
  _installsItself({ mac, build }) {
    return Boolean(build?.running || (this._upload?.mac === mac && this._upload.busy));
  }

  // Whether there is firmware that somebody has to install
  _waitsForInstall(device) {
    return (
      this._hasUpdate(device) && !device.update.in_progress && !this._installsItself(device)
    );
  }

  // The newest espnow2mqtt that anything here knows of
  _newest() {
    const versions = this._data.bridges.flatMap((bridge) => {
      const { installed_version: installed, latest_version: latest } =
        this.hass.states[bridge.update_entity]?.attributes ?? {};
      // ESPHome gives a bridge from somebody's own YAML another kind of version
      return [bridge.health.version, installed === bridge.health.version && latest];
    });
    return [this._data.version, ...versions]
      .filter(release)
      .reduce((a, b) => (a && !isNewer(b, a) ? a : b), undefined);
  }

  // The version that a device could be built with now, if that brings it something new
  _newerVersion(device) {
    const isOlder = isNewer(this._data.device_version, device.library);
    return !this._hasUpdate(device) && isOlder ? this._newest() : undefined;
  }

  // Whether ESPHome builds a new version for the device after one click
  _buildsHere(device) {
    const { cable, elsewhere } = this._toBuild([device]);
    return !cable.length && !elsewhere.length;
  }

  // Whether the card for new firmware is what somebody looks for now. Otherwise the values go first.
  _needsFirmware(device) {
    if (this._data.has_esphome && device.changed_file) return true;
    return Boolean(this._newerVersion(device)) && !this._buildsHere(device);
  }

  // An older device goes on working, so this is no problem
  _renderNewerVersion(device) {
    const newest = this._newerVersion(device);
    if (!newest) return nothing;
    if (this._buildsHere(device)) {
      const { ready } = this._toBuild([device]);
      return html`<div class="newer">
        <p class="hint grow">
          espnow2mqtt ${newest} is out. This device works without it.
          <a href="${DOCS}/changelog" target="_blank" rel="noreferrer">What's new</a>
        </p>
        <button
          ?disabled=${!ready.length}
          @click=${() => this._askFirst([device], () => this._build(device, newest))}
        >
          Update
        </button>
      </div>`;
    }
    let how = "build its firmware again and install it over USB";
    if (device.sw_version === device.library) how = "install it from your browser again, over USB";
    else if (device.update) {
      how = `build its firmware again and install it ${this._data.firmware_key ? "below" : "over ESP-NOW"}`;
    }
    return html`<p class="hint">
      espnow2mqtt ${newest} is out. This device works without it. To update, ${how}.
      <a href="${DOCS}/updates#new-version" target="_blank" rel="noreferrer">Show how</a>
    </p>`;
  }

  // A device that already has the firmware that this one is offered, because both take the same
  _sameFirmware({ mac, update }) {
    return this._byName(this._data.devices).find(
      (d) =>
        d.mac !== mac &&
        update.product &&
        d.update?.product === update.product &&
        d.update.installed === update.latest,
    );
  }

  _buildHint({ running, percent }) {
    if (!running) return "Its update failed";
    return percent === null ? "Waiting for its new firmware" : `Building its firmware: ${percent}%`;
  }

  _firmwareHint(device) {
    if (device.update.in_progress) return "Updating";
    const other = this._sameFirmware(device);
    return other ? `Can take the new firmware of ${this._name(other)}` : "Firmware to install";
  }

  _canInstall(device) {
    return this._waitsForInstall(device) && Boolean(this._bridge(device.bridge)?.online);
  }

  // ESPHome's integration has the firmware of a bridge that came from the browser
  _bridgeUpdate(bridge) {
    const state = this.hass.states[bridge?.update_entity];
    if (!state) return null;
    const { latest_version: latest, in_progress: running, update_percentage: percent } = state.attributes;
    return running || state.state === "on" ? { latest, running, percent } : null;
  }

  async _installOnBridge(bridge) {
    // It is offline for a while afterwards, and that is no reason to worry
    this._bridgesUpdating = { ...this._bridgesUpdating, [bridge.name]: Date.now() };
    try {
      await this.hass.callService("update", "install", { entity_id: bridge.update_entity });
    } catch (error) {
      this._bridgesUpdating = { ...this._bridgesUpdating, [bridge.name]: undefined };
      this._fire("hass-notification", { message: error.message });
    }
  }

  // The button that makes a device blink or beep, if it has one and Home Assistant can press it
  _identify(device) {
    const entity = device.entities.find((e) => e.platform === "button" && e.device_class === "identify");
    const state = this.hass.states[entity?.entity_id];
    return state && state.state !== "unavailable" ? entity.entity_id : undefined;
  }

  async _showWhichOne(device) {
    try {
      await this.hass.callService("button", "press", { entity_id: this._identify(device) });
      const when = device.awake ? "now" : "as soon as it is awake";
      this._fire("hass-notification", { message: `${this._name(device)} shows itself ${when}` });
    } catch (error) {
      this._fire("hass-notification", { message: error.message });
    }
  }

  async _checkForUpdate(bridge) {
    this._checking = bridge.name;
    try {
      const { version, is_new: isNew } = await this._call("check_for_update", { bridge: bridge.name });
      this._fire("hass-notification", {
        message: isNew
          ? `Version ${version} of the bridge's firmware is available`
          : `The bridge is up to date with version ${version}`,
      });
    } catch (error) {
      this._fire("hass-notification", { message: `Can't check for updates. ${error.message}` });
    } finally {
      this._checking = undefined;
    }
  }

  // How Home Assistant reaches the bridge, if it is on a USB cable
  _usb(bridge) {
    return this._data.usb?.find(({ mac }) => mac === bridge.mac);
  }

  // Its entity in ESPHome's integration needs no MQTT
  _missesOnlyMqtt(bridge) {
    if (this._usb(bridge)) return false;
    const state = this.hass.states[bridge.update_entity]?.state;
    const reachable = state !== undefined && state !== "unavailable";
    const waited = this._now - Date.parse(bridge.since) > RECONNECT_MS;
    return this._data.mqtt_connected && reachable && waited;
  }

  // Nothing to worry about yet. After a restart of Home Assistant, "since" is too late
  _isShortBreak(bridge) {
    const since = Date.parse(bridge.offline_since ?? bridge.since);
    return !bridge.online && !this._usb(bridge) && this._now - since < SHORT_BREAK_MS;
  }

  _restartsWithUpdate(bridge) {
    return !bridge.online && Date.now() - (this._bridgesUpdating?.[bridge.name] ?? 0) < RESTART_MS;
  }

  _secondsLeft(bridge) {
    const { ends_in: endsIn } = bridge.pairing;
    if (endsIn === null) return null;
    return Math.max(0, Math.round(endsIn - (this._now - this._received) / 1000));
  }

  // Navigation

  _go(path) {
    history.pushState(null, "", path);
    window.dispatchEvent(new CustomEvent("location-changed", { detail: { replace: false } }));
  }

  _link(event, path) {
    if (event.ctrlKey || event.metaKey || event.shiftKey || event.button) return;
    event.preventDefault();
    this._go(path);
  }

  _fire(type, detail = {}) {
    this.dispatchEvent(new CustomEvent(type, { detail, bubbles: true, composed: true }));
  }

  // The page

  render() {
    if (!this.hass) return nothing;
    const mac = this._macIn(this.route?.path);
    const device = mac && this._data?.devices?.find((d) => d.mac === mac);
    return html`
      ${this._renderToolbar(mac, device)}
      <main>${this._renderBody(mac, device)}</main>
      ${this._renderDialog()}
    `;
  }

  _renderToolbar(mac, device) {
    const hidden = this.hass.dockedSidebar === "always_hidden";
    let button = nothing;
    if (mac) {
      button = html`<button class="icon" aria-label="Back" @click=${() => this._go(HOME)}>
        ${icon("arrow-left")}
      </button>`;
    } else if (this.narrow || hidden) {
      button = html`<button
        class="icon"
        aria-label="Menu"
        @click=${() => this._fire("hass-toggle-menu")}
      >
        ${icon("menu")}
      </button>`;
    }
    return html`<header>
      ${button}
      <h1>${mac ? (device ? this._name(device) : "Device") : "ESP-NOW"}</h1>
      <a class="icon" href=${DOCS} target="_blank" rel="noreferrer" aria-label="Help">
        ${icon("help-circle-outline")}
      </a>
    </header>`;
  }

  _renderBody(mac, device) {
    const data = this._data;
    if (this._error) return this._renderNotice("alert-circle-outline", "The page can't load", this._error);
    if (!data) return html`<div class="loading" role="status">Loading</div>`;
    if (!data.loaded) {
      return this._renderNotice(
        "alert-circle-outline",
        "ESP-NOW is not running",
        "Check the ESP-NOW integration under Settings, Devices & services.",
      );
    }
    if (mac && !device) {
      return this._renderNotice(
        "help-network-outline",
        "This device is not paired",
        "It was forgotten, or it has another address.",
        html`<button class="primary" @click=${() => this._go(HOME)}>Show all devices</button>`,
      );
    }
    return html`
      ${data.mqtt_connected
        ? nothing
        : this._renderAlert("bad", "Home Assistant is not connected to the MQTT broker. This page shows what it knew last.")}
      ${data.finds_devices ? nothing : this._renderNoDiscovery()}
      ${device ? this._renderDevice(device) : this._renderOverview(data)}
    `;
  }

  _renderNoDiscovery() {
    const path = "/config/integrations/integration/mqtt";
    return this._renderAlert(
      "bad",
      html`Devices get no entities, because Home Assistant doesn't look for them. In the options of
        <a href=${path} @click=${(event) => this._link(event, path)}>the MQTT integration</a>, turn on
        discovery and set the discovery prefix to homeassistant.`,
    );
  }

  _renderNotice(symbol, title, text, action = nothing) {
    return html`<section class="card notice">
      ${icon(symbol)}
      <h2>${title}</h2>
      <p>${text}</p>
      ${action}
    </section>`;
  }

  _renderAlert(tone, text, symbol = "alert-outline") {
    return html`<div class="alert ${tone}" role="alert">
      ${icon(symbol)}<span>${text}</span>
    </div>`;
  }

  _newBridges() {
    // One that is offline can be found, too, and its own card says what to do
    const known = this._data.bridges.map((b) => b.mac);
    return Object.values(this._found).filter(({ mac }) => !known.includes(mac));
  }

  _renderFound() {
    const names = this._newBridges().map(({ name }) => name);
    if (!names.length) return nothing;
    const path = "/config/integrations/dashboard";
    return html`<section class="card">
      <div class="heading">
        <h2 class="grow">${names.length > 1 ? "New bridges" : "New bridge"} on your network</h2>
        <a class="button primary" href=${path} @click=${(event) => this._link(event, path)}>Add</a>
      </div>
      <p class="hint">
        ${names.join(", ")}. Add it in Home Assistant's settings, where it is listed as discovered.
      </p>
    </section>`;
  }

  // The bridges on USB cables that MQTT has never seen
  _strandedBridges() {
    const known = this._data.bridges.map((b) => b.mac);
    return (this._data.usb ?? []).filter(({ mac }) => !known.includes(mac));
  }

  _renderStranded() {
    return this._strandedBridges().map(
      ({ title, state, detail }) => html`<section class="card bridge">
        <div class="heading">
          <span class="badge bad">${icon("access-point")}</span>
          <div class="grow">
            <h2>${title}</h2>
            <p class="status"><span class="dot bad"></span> Offline</p>
          </div>
        </div>
        <p class="hint">${this._usbProblem({ state, detail })}</p>
      </section>`,
    );
  }

  _usbProblem({ state, detail }) {
    return html`${USB_PROBLEMS[state]}
    ${detail ? html`<span class="detail">${detail}.</span>` : nothing}
    ${state === "no_port" || state === "no_bridge"
      ? html`<a href=${SETTINGS} @click=${(event) => this._link(event, SETTINGS)}>Change the port</a>.`
      : nothing}`;
  }

  _renderOverview(data) {
    if (!data.bridges.length) {
      if (this._newBridges().length || this._strandedBridges().length)
        return html`${this._renderFound()} ${this._renderStranded()}`;
      return this._renderNotice(
        "access-point-off",
        "No bridge yet",
        "Set up an ESP-NOW bridge that uses the same MQTT broker as Home Assistant. It appears here by itself.",
        html`<a class="button primary" href="${DOCS}/flash" target="_blank" rel="noreferrer">
            Set up a bridge
          </a>
          <p class="hint">
            Is it on a USB cable?
            <a href=${SETTINGS} @click=${(event) => this._link(event, SETTINGS)}>Select its port</a>
          </p>`,
      );
    }
    return html`
      ${this._renderRequests(data.devices)} ${this._renderProblems(data.devices)}
      ${this._renderFound()} ${this._renderStranded()}
      ${data.bridges.map((bridge) => this._renderBridge(bridge))} ${this._renderUpdates(data.devices)}
      ${this._renderDevices(data)} ${data.bridges.map((bridge) => this._renderAllLinks(bridge))}
      ${this._renderActivity(data.activity, true)}
      ${data.devices.length ? this._renderPairButton(data, "fab") : nothing}
    `;
  }

  _renderPairButton({ mqtt_connected, bridges }, style) {
    return html`<button
      class=${style}
      ?disabled=${!mqtt_connected || !bridges.some((b) => b.online)}
      @click=${() => this._openPairing()}
    >
      ${icon("plus")} Pair new device
    </button>`;
  }

  _renderProblems(devices) {
    const found = this._byName(devices)
      .filter((device) => !this._isBehindQuiet(device)) // the relay is the one to look at
      .map((device) => [device, this._problems(device)])
      .filter(([, problems]) => problems.length);
    if (!found.length) return nothing;
    return html`<section class="card problems">
      <div class="heading"><h2>Needs attention</h2></div>
      <ul>
        ${found.map(
          ([device, problems]) => html`<li>
            ${this._renderDevicePath(
              device,
              html`<span class="tint ${problems[0].tone}">${icon(problems[0].symbol)}</span>
                <span class="grow">
                  <strong>${this._name(device)}</strong>
                  ${problems.map(({ text }) => html`<span class="line">${text}</span>`)}
                </span>
                ${icon("chevron-right")}`,
            )}
          </li>`,
        )}
      </ul>
    </section>`;
  }

  _renderDevicePath(device, content) {
    const path = `${HOME}/device/${device.mac}`;
    return html`<a class="row" href=${path} @click=${(event) => this._link(event, path)}>
      ${content}
    </a>`;
  }

  _renderBridge(bridge) {
    const count = this._deviceCount(bridge);
    // The rest is only true while the bridge is there to say it
    const health = bridge.online ? bridge.health : { version: bridge.health.version };
    const wifi = number(health.wifi_rssi);
    const facts = [
      ["Devices", health.max_devices ? `${count} of ${health.max_devices}` : count],
      ["Wi-Fi signal", wifi !== null && `${signal(wifi).word}, ${wifi} dBm`],
      ["Connection", bridge.port && "USB"],
      ["Channel", health.channel],
      ["Transmit power", health.low_power && "Low, so its range is shorter"],
      ["Running for", number(health.uptime) !== null && capital(duration(health.uptime))],
      ["Free memory", number(health.free_heap) !== null && `${Math.round(health.free_heap / 1024)} KB`],
      ["Firmware", health.version],
      ["Backup", bridge.online && bridge.backup],
    ].filter(([, value]) => value || value === 0);
    const left = this._secondsLeft(bridge);
    const restarts = this._restartsWithUpdate(bridge) || this._isShortBreak(bridge);
    const tone = bridge.online ? "good" : restarts ? "idle" : "bad";
    const since = bridge.offline_since && (this._now - Date.parse(bridge.offline_since)) / 1000;
    const gone = since > 0 && !restarts ? duration(since) : "";
    return html`<section class="card bridge">
      <div class="heading">
        <span class="badge ${tone}">${icon("access-point")}</span>
        <div class="grow">
          <h2>${this._bridgeName(bridge)}</h2>
          <p class="status">
            <span class="dot ${tone}"></span>
            ${bridge.online ? "Online" : `Offline${gone ? ` for ${gone}` : ""}`}
          </p>
        </div>
        ${bridge.online && this.hass.states[bridge.update_entity] && !this._bridgeUpdate(bridge)?.running
          ? this._renderIconButton(
              "update",
              this._checking === bridge.name ? "Checking for updates" : "Check for updates",
              () => this._checkForUpdate(bridge),
              this._checking === bridge.name ? "busy" : "",
              Boolean(this._checking),
            )
          : nothing}
        ${bridge.device_id
          ? html`${this._renderIconButton("pencil-outline", "Edit", () =>
                this._openRename(
                  bridge.device_id,
                  this._bridgeOwnName(bridge),
                  bridge.title,
                  bridge.name,
                ),
              )}
              ${this._renderDeviceLink(bridge.device_id)}`
          : nothing}
      </div>
      ${this._renderBridgeUpdate(bridge)}
      ${bridge.online || this._restartsWithUpdate(bridge)
        ? nothing
        : this._renderOffline(bridge, count)}
      ${this._renderBackup(bridge, count)}
      ${bridge.pairing.status === "open"
        ? html`<button class="pairing" @click=${() => this._openPairing(bridge.name)}>
            ${icon("link-variant")}
            <span>Looking for a new device</span>
            ${left === null ? nothing : html`<span class="time">${clock(left)}</span>`}
          </button>`
        : nothing}
      <dl class="facts ${facts.length < 4 ? "few" : ""}">
        ${facts.map(([term, value]) => html`<div><dt>${term}</dt><dd>${value}</dd></div>`)}
      </dl>
    </section>`;
  }

  _renderOffline(bridge, devices) {
    if (this._isShortBreak(bridge)) {
      return html`<p class="hint">It may only be restarting, which takes about a minute.</p>`;
    }
    if (this._missesOnlyMqtt(bridge)) {
      return this._renderOffer(
        "The bridge can't connect to MQTT",
        "It has power and Wi-Fi. If the login or the address of your MQTT broker has changed, the bridge needs the new one.",
        html`<button
          class="primary"
          @click=${() => (this._dialog = { kind: "connect", bridge: bridge.name })}
        >
          Connect
        </button>`,
      );
    }
    const usb = this._usb(bridge);
    const advice = usb
      ? this._usbProblem(usb)
      : "Check its power and Wi-Fi. It can help to unplug it for a moment.";
    if (!devices) {
      return this._renderOffer(
        "No device uses this bridge",
        advice,
        html`<button @click=${() => (this._dialog = { kind: "remove-bridge", bridge: bridge.name })}>
          Remove
        </button>`,
      );
    }
    const [successor] = this._successors(bridge);
    return html`${this._renderOffer(
      `${count(devices, "device")} can't report until the bridge is back`,
      html`${advice}
      ${successor
        ? nothing
        : this._hasBackup(bridge)
          ? "If it is broken, a new bridge gets its devices back from the backup."
          : "If it is broken, you need a new one."}`,
      successor
        ? nothing
        : html`<button
            @click=${() => this._openReplaceBridge(bridge)}
          >
            Replace
          </button>`,
    )}
    ${successor
      ? this._renderOffer(
          "Do you want to replace this bridge?",
          `${this._bridgeName(successor)} is new and can take over its ${count(devices, "device")}.`,
          html`<button
            class="primary"
            @click=${() =>
              (this._dialog = { kind: "take-over", old: bridge.name, bridge: successor.name })}
          >
            Replace
          </button>`,
        )
      : nothing}`;
  }

  _renderOffer(title, text, action = nothing) {
    return html`<div class="offer">
      <p>
        <strong>${title}</strong>
        <span class="secondary">${text}</span>
      </p>
      ${action}
    </div>`;
  }

  _hasBackup(bridge) {
    return bridge.backup_state === "on";
  }

  // The devices that a new bridge has from the backup of an earlier one
  _renderReturn({ restore }) {
    const [title, text] = this._return(restore);
    return this._renderOffer(title, text);
  }

  _return({ missing, done_at: done }) {
    if (done) return ["All devices are back", "The new bridge has taken over."];
    const names = missing.map((mac) => this._data.devices.find((d) => d.mac === mac)).map((d) => this._name(d));
    const shown = names.slice(0, MISSING_NAMES).join(", ");
    const more = names.length - MISSING_NAMES;
    return [
      `${names.length === 1 ? "1 device isn't" : `${names.length} devices aren't`} back yet`,
      `${shown}${more > 0 ? ` and ${more} more` : ""}. They find the new bridge by themselves. One that sleeps does it when it next wakes.`,
    ];
  }

  _showsReturn({ restore }) {
    if (!restore) return false;
    const { at, done_at: done } = restore;
    // After that, a device that stays away is listed as silent
    return this._now - Date.parse(done ?? at) < (done ? RETURNED_MS : RETURN_MS);
  }

  _renderConnect(dialog) {
    if (dialog.phase === "started") {
      return html`
        <h2 id="dialog-title">The login works</h2>
        <p>The bridge restarts with it and is back in about a minute.</p>
        <div class="buttons">
          <button class="primary" @click=${() => this._close()}>Done</button>
        </div>
      `;
    }
    return html`
      <h2 id="dialog-title">Connect the bridge to MQTT?</h2>
      <p>
        Home Assistant gives the bridge the address and the login of its own MQTT integration. The
        bridge tries them first, and keeps them only if they work.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="primary"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              await this._call("connect_bridge", { bridge: dialog.bridge });
              return { phase: "started" };
            })}
        >
          ${dialog.busy ? "Connecting" : "Connect"}
        </button>
      </div>
    `;
  }

  _deviceCount({ name }) {
    return this._data.devices.filter((d) => d.bridge === name).length;
  }

  // The bridges that can get the devices of one that is gone
  _successors(bridge) {
    if (bridge.backup_state !== "on") return [];
    return this._data.bridges.filter(
      (b) => b.online && b.can_take_over && !this._deviceCount(b),
    );
  }

  _renderBridgeUpdate(bridge) {
    if (this._restartsWithUpdate(bridge)) {
      return html`<p class="hint" role="status">
        The bridge restarts with its new version. This takes about a minute.
      </p>`;
    }
    const update = bridge.online && this._bridgeUpdate(bridge);
    if (!update) return nothing;
    if (update.running) {
      return html`<p class="hint" role="status">Installing version ${update.latest}</p>
        <progress max="100" .value=${update.percent ?? 0} aria-label="Progress"></progress>`;
    }
    return html`<div class="offer">
      <p>
        <strong>Version ${update.latest} is available</strong>
        <span class="secondary">
          Your devices stay paired. They can't reach the bridge for about a minute.
        </span>
      </p>
      <button class="primary" @click=${() => this._installOnBridge(bridge)}>Install</button>
    </div>`;
  }

  // Only what needs attention. The key itself is behind the pencil
  _renderBackup(bridge, devices) {
    if (!bridge.online) return nothing;
    if (this._showsReturn(bridge)) return this._renderReturn(bridge);
    const { backup_state: state, backup_error: error } = bridge;
    if (state === "unreadable") {
      return this._renderOffer(
        "This bridge can't open the backup",
        "It found a backup of earlier devices, but that has another key. If you saved the key, enter it before you pair a device, and they all come back. Without it, pair them again.",
        html`<button @click=${() => this._openBackupKey("enter")}>Enter the key</button>`,
      );
    }
    // A new bridge gets the key and its devices in a moment
    if (!devices || this._now - Date.parse(bridge.since) < SHORT_BREAK_MS) return nothing;
    if (bridge.health.devices === 0 && ["none", "off"].includes(state)) {
      return this._renderOffer(
        `This bridge doesn't know your ${count(devices, "device")}`,
        "It is new and found no backup. Pair them again, and they keep their names and their history.",
        html`<button @click=${() => this._openPairing(bridge.name)}>Pair</button>`,
      );
    }
    if (!this._data.has_backup_key) return nothing;
    const guide = html`<a class="button" href="${DOCS}/backup#backup-of-the-bridge" target="_blank" rel="noreferrer"
      >Show how</a
    >`;
    if (state === "failed" || (error && state !== "on")) {
      return this._renderOffer(
        "The backup doesn't work",
        error ? `${error}.` : "If this bridge breaks, you have to pair its devices again.",
        guide,
      );
    }
    if (state !== "off") return nothing;
    return this._renderOffer(
      "This bridge has no backup",
      `If it breaks, you have to pair its ${count(devices, "device")} again.`,
      guide,
    );
  }

  _renderIconButton(symbol, text, action, style = "", disabled = false) {
    return html`<button
      class="icon ${style}"
      title=${text}
      aria-label=${text}
      ?disabled=${disabled}
      @click=${action}
    >
      ${icon(symbol)}
    </button>`;
  }

  _renderDeviceLink(id) {
    const path = `/config/devices/device/${id}`;
    return html`<a
      class="icon"
      href=${path}
      title="Open in Home Assistant"
      aria-label="Open in Home Assistant"
      @click=${(event) => this._link(event, path)}
    >
      ${icon("cog-outline")}
    </a>`;
  }

  // Devices

  _byName(devices) {
    return [...devices].sort((a, b) => this._name(a).localeCompare(this._name(b)));
  }

  _sorted(devices) {
    const value = {
      name: (d) => this._name(d).toLowerCase(),
      signal: (d) => this._rssi(d),
      loss: (d) => d.loss,
      battery: (d) => this._battery(d),
      seen: (d) => d.last_seen,
    }[this._sort.by];
    const order = this._sort.down ? -1 : 1;
    // What nobody knows is always at the end
    const compare = (a, b) =>
      (a === null) - (b === null) || (a < b ? -order : a > b ? order : 0);
    return [...devices].sort(
      (a, b) => compare(value(a), value(b)) || this._name(a).localeCompare(this._name(b)),
    );
  }

  _renderDevices(data) {
    const { devices, bridges } = data;
    if (!devices.length) {
      return this._renderNotice(
        "devices",
        "No devices yet",
        "Pair a device, and it shows up here and under the MQTT integration.",
        html`${this._renderPairButton(data, "primary")}
          <p>
            Nothing to pair yet?
            <a href="${DOCS}/test-device" target="_blank" rel="noreferrer">Install the test device</a>
            on a second board from your browser, or
            <a href="${DOCS}/devices" target="_blank" rel="noreferrer">make your own</a>.
          </p>`,
      );
    }
    // Without a relay and a second bridge, every device connects in the same way
    const hasPaths = bridges.length > 1 || devices.some((d) => this._via(d));
    const showPaths = hasPaths && this._view === "connections";
    const tab = (view, text) => html`<button
      aria-pressed=${view === (showPaths ? "connections" : "list")}
      @click=${() => (this._view = view)}
    >
      ${text}
    </button>`;
    const tabs = hasPaths
      ? html`<div class="tabs">${tab("list", "List")} ${tab("connections", "Connections")}</div>`
      : nothing;
    if (showPaths) {
      return html`<section class="card devices">
        <div class="heading"><h2 class="grow">Devices</h2>${tabs}</div>
        ${this._renderConnections(devices, bridges)}
      </section>`;
    }
    // The field goes away with the eighth device, and what was in it must not hide the others
    const query = devices.length >= SEARCH_FROM ? this._query.trim().toLowerCase() : "";
    const found = devices.filter((d) =>
      [this._name(d), d.model, d.mac, this._area(d) ?? ""].some((t) =>
        t.toLowerCase().includes(query),
      ),
    );
    const heading = (by, text) => {
      const active = this._sort.by === by;
      return html`<button
        class="sort ${active ? "active" : ""}"
        aria-pressed=${active}
        @click=${() => (this._sort = { by, down: active && !this._sort.down })}
      >
        ${text}${active ? icon(this._sort.down ? "arrow-down" : "arrow-up") : nothing}
      </button>`;
    };
    return html`<section class="card devices">
      <div class="heading">
        <h2 class="grow">Devices</h2>
        ${devices.length >= SEARCH_FROM
          ? html`<label class="search">
              ${icon("magnify")}
              <input
                type="search"
                placeholder="Search"
                aria-label="Search devices"
                .value=${this._query}
                @input=${(event) => (this._query = event.target.value)}
              />
              </label>
              <label class="sort-by">
                ${icon("sort")}
                <select
                  aria-label="Sort devices"
                  @change=${(event) => {
                    const [by, , down] = SORTS[event.target.selectedIndex];
                    this._sort = { by, down };
                  }}
                >
                  ${SORTS.map(
                    ([by, text]) =>
                      html`<option ?selected=${this._sort.by === by}>${text}</option>`,
                  )}
                </select>
              </label>`
          : nothing}
        ${tabs}
      </div>
      <div class="columns">
        ${heading("name", "Name")} ${heading("signal", "Signal")} ${heading("loss", "Packet loss")}
        ${heading("battery", "Battery")} ${heading("seen", "Last seen")}
      </div>
      ${found.length
        ? html`<ul>
            ${this._sorted(found).map((d) => this._renderRow(d, bridges.length > 1))}
          </ul>`
        : html`<p class="hint">No device matches “${this._query}”.</p>`}
      ${this._renderUpdateAll(devices)}
    </section>`;
  }

  // If its YAML has more than the device, and no firmware with that waits already
  _isChanged(device) {
    return Boolean(this._data.has_esphome && device.changed_file) && !this._hasUpdate(device);
  }

  // Once for all devices, whether they were changed in ESPHome or could have a newer espnow2mqtt.
  // The page of each one says how it gets that.
  _renderUpdateAll(devices) {
    const older = devices.filter((d) => this._newerVersion(d));
    const changed = devices.filter((d) => this._isChanged(d));
    const all = devices.filter((d) => older.includes(d) || changed.includes(d));
    if (!all.length) return nothing;
    const one = all.length === 1;
    const who = one ? this._name(all[0]) : `${all.length} devices`;
    const version = `espnow2mqtt ${this._newest()}`;
    let text = `${who} can get ${version}. ${one ? "It works" : "They work"} without it.`;
    if (!older.length) text = `${who} ${one ? "was" : "were"} changed in ESPHome.`;
    else if (changed.length) text = `${who} can get your changes from ESPHome and ${version}.`;
    const { ready, waiting, cable, elsewhere } = this._toBuild(all);
    // How to update matters only for what the button leaves out
    const [page, link] = cable.length || elsewhere.length
      ? ["updates#new-version", "Show how"]
      : ["changelog", "What's new"];
    return html`<div class="version">
      <p class="hint grow">
        ${text}
        ${older.length
          ? html`<a href="${DOCS}/${page}" target="_blank" rel="noreferrer">${link}</a>`
          : nothing}
      </p>
      ${ready.length || waiting.length
        ? html`<button
            ?disabled=${!ready.length}
            @click=${() => (this._dialog = { kind: "build" })}
          >
            ${one ? "Update it" : "Update them"}
          </button>`
        : nothing}
    </div>`;
  }

  // Which of these devices ESPHome can build for now, which ones are not ready for that, which ones
  // it doesn't have, such as those from Arduino, and which ones need a cable
  _toBuild(devices) {
    const groups = { ready: [], waiting: [], elsewhere: [], cable: [] };
    for (const device of this._byName(devices)) {
      const takes = this._data.has_esphome && this._data.firmware_key && device.update;
      const busy = device.build?.running || device.update?.in_progress;
      const online = this._bridge(device.bridge)?.online;
      const group = device.not_in_esphome ? "elsewhere" : busy || !online ? "waiting" : "ready";
      groups[takes ? group : "cable"].push(device);
    }
    return groups;
  }

  // Builds for all devices that were changed in ESPHome or have an older version of espnow2mqtt
  _renderBuildAll(dialog) {
    const { devices } = this._data;
    const { ready, cable, elsewhere } = this._toBuild(
      devices.filter((d) => this._isChanged(d) || this._newerVersion(d)),
    );
    const version = `espnow2mqtt ${this._newest()}`;
    const changed = ready.some((d) => this._isChanged(d));
    const older = ready.some((d) => this._newerVersion(d));
    const gets = (device) =>
      [this._isChanged(device) && "your changes", this._newerVersion(device) && version]
        .filter(Boolean)
        .join(" and ");
    const names = (devices) => devices.map((d) => this._name(d)).join(", ");
    const risky = ready.filter(hasNoWayBack);
    const start = async () => {
      const calls = ready.map((d) =>
        this._call("build", { mac: d.mac, version: this._newerVersion(d) }),
      );
      const failed = (await Promise.allSettled(calls)).find((c) => c.status === "rejected");
      if (failed) throw failed.reason;
    };
    return html`
      <h2 id="dialog-title">
        Update
        ${changed ? (ready.length === 1 ? names(ready) : `${ready.length} devices`) : `to ${version}`}
      </h2>
      <p>ESPHome builds new firmware for these, and the bridge sends it to them:</p>
      <ul class="names">
        ${ready.map(
          (d) => html`<li>${this._name(d)}${changed && older ? `: ${gets(d)}` : nothing}</li>`,
        )}
      </ul>
      <p>
        Each build can take several minutes. It uses the YAML as it is now, with your latest
        changes. You can close this page.
      </p>
      ${elsewhere.length
        ? html`<p>
            ESPHome doesn't have these, so build them as before and choose the file on their pages:
            ${names(elsewhere)}.
          </p>`
        : nothing}
      ${cable.length
        ? html`<p>You can update these only over USB: ${names(cable)}.</p>`
        : nothing}
      ${risky.length ? this._renderRisk(risky, ready.length > risky.length) : nothing}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class=${risky.length ? "danger" : "primary"}
          ?disabled=${dialog.busy || !ready.length}
          @click=${() => this._run(start)}
        >
          Install from ESPHome${risky.length ? " anyway" : ""}
        </button>
      </div>
    `;
  }

  // Under each bridge, the devices by the way of their latest packet. A relay's own packets can
  // take another way than the ones that it passes on, so it stands for itself and for that way.
  _renderConnections(devices, bridges) {
    const reasons = new Set(
      devices
        .filter((d) => this._via(d) && this._rssi(d) === null)
        .map((d) => this._whyNoSignal(d, "the devices behind it")),
    );
    const nodes = (found) => found.map((d) => html`<li>${this._renderNode(d)}</li>`);
    return html`<div class="tree">
        ${bridges.map((bridge) => {
          const own = this._byName(devices.filter((d) => d.bridge === bridge.name));
          const ways = new Map();
          for (const device of own) {
            const way = this._viaText(device) ?? "";
            ways.set(way, [...(ways.get(way) ?? []), device]);
          }
          const direct = ways.get("") ?? [];
          ways.delete("");
          return html`<div class="root">
              <span class="tint ${bridge.online ? "good" : "bad"}">${icon("access-point")}</span>
              <strong class="grow">${this._bridgeName(bridge)}</strong>
              ${bridge.online ? nothing : html`<small>Offline</small>`}
            </div>
            <ul>
              ${nodes(direct)}
              ${[...ways].map(
                ([way, behind]) => html`<li>
                  <span class="row way">Through ${way}</span>
                  <ul>
                    ${nodes(behind)}
                  </ul>
                </li>`,
              )}
            </ul>`;
        })}
      </div>
      ${[...reasons].map((reason) => html`<p class="hint">${reason}</p>`)}`;
  }

  _renderNode(device) {
    return this._renderDevicePath(
      device,
      html`<span class="grow name"><strong>${this._name(device)}</strong></span>
        ${this._isQuiet(device)
          ? html`<span class="seen warn">
              ${icon("alert-outline")}${ago(device.last_seen, this._now)}
            </span>`
          : html`<span class="signal">${this._renderSignal(device)}</span>`}`,
    );
  }

  _renderRow(device, showBridge) {
    const battery = this._battery(device);
    const bridge = showBridge && this._bridge(device.bridge);
    const about = [
      device.model,
      this._area(device),
      bridge && this._bridgeName(bridge),
    ];
    const via = this._via(device);
    return html`<li>
      ${this._renderDevicePath(
        device,
        html`<span class="name">
          <strong>${this._name(device)}</strong>
          <small>${about.filter(Boolean).join(" · ")}</small>
          ${device.build
            ? html`<small class=${device.build.running ? "new" : "bad"}>
                ${this._buildHint(device.build)}
              </small>`
            : this._hasUpdate(device)
              ? html`<small class="new">${this._firmwareHint(device)}</small>`
              : device.changed_file
                ? html`<small class="new">Update available</small>`
                : nothing}
        </span>
        <span class="signal">
          ${this._renderSignal(device)}
          ${via
            ? html`<small title=${this._rssi(device) === null ? this._whyNoSignal(device, "it") : `Its signal at ${this._nextRelay(device) ?? "the first relay"}`}
                >via ${this._viaText(device)}</small
              >`
            : nothing}
        </span>
        <span class="loss ${lossTone(device.loss)}">
          ${device.loss === null
            ? html`<span class="unknown">${device.rssi === null ? "" : "Measuring"}</span>`
            : html`${device.loss}%<span class="unit"> lost</span>`}
        </span>
        <span class="battery ${battery !== null && battery < LOW_BATTERY ? "bad" : ""}">
          ${battery === null ? "" : html`${icon(batteryIcon(battery))}${battery}%`}
        </span>
        <span class="seen ${this._isQuiet(device) ? "warn" : ""}">
          ${this._isQuiet(device) ? icon("alert-outline") : nothing}${ago(
            device.last_seen,
            this._now,
          )}
        </span>`,
      )}
    </li>`;
  }

  _renderSignal(device) {
    const rssi = this._rssi(device);
    if (rssi === null) {
      return this._via(device) ? nothing : html`<span class="unknown">Unknown</span>`;
    }
    const { bars, word, tone } = signal(rssi);
    return html`<span class="level">
      <span class="bars ${tone}" role="img" aria-label=${word}>
        ${[1, 2, 3, 4].map(
          (n) => html`<i class=${n <= bars ? "on" : ""} style="height: ${n * 25}%"></i>`,
        )}
      </span>
      <span class="dbm">${rssi} dBm</span>
    </span>`;
  }

  // What devices may do

  _renderEntityName(id) {
    const name = this.hass.states[id]?.attributes.friendly_name;
    return name ? html`<b>${name}</b> <small>${id}</small>` : html`<b>${id}</b>`;
  }

  _renderRequest([kind, name, rest]) {
    if (kind === "state") {
      return html`read ${rest ? html`<b>${rest}</b> of ` : nothing}${this._renderEntityName(name)}`;
    }
    return html`run <b>${name}</b>${rest
        ? html` on ${this._renderEntityName(rest)}`
        : ", with its own choice of details"}`;
  }

  async _decide(device, request, allowed) {
    try {
      await this._call("decide", { mac: device.mac, request, allowed });
    } catch (error) {
      this._fire("hass-notification", { message: error.message });
    }
  }

  _renderRequests(devices) {
    const asking = devices.flatMap((d) => d.requests.map((request) => [d, request]));
    if (!asking.length) return nothing;
    return html`<section class="card requests">
      <div class="heading"><h2>Waiting for your permission</h2></div>
      <ul>
        ${asking.map(
          ([device, request]) => html`<li>
            ${icon(request[0] === "state" ? "eye-outline" : "play-circle-outline")}
            <span class="grow">
              Allow <b>${this._name(device)}</b> to ${this._renderRequest(request)}?
            </span>
            <span class="answers">
              <button class="text" @click=${() => this._decide(device, request, false)}>
                Don't allow
              </button>
              <button class="primary" @click=${() => this._decide(device, request, true)}>
                Allow
              </button>
            </span>
          </li>`,
        )}
      </ul>
      ${asking.some(([, [kind]]) => kind === "action")
        ? html`<p class="hint">
            An action that you allow runs the next time the device asks for it.
          </p>`
        : nothing}
    </section>`;
  }

  _renderDecisions(device) {
    if (!device.decisions.length) return nothing;
    return html`<section class="card requests">
      <div class="heading"><h2>Permissions</h2></div>
      <ul>
        ${device.decisions.map(
          ([request, allowed]) => html`<li>
            ${icon(allowed ? "check" : "cancel")}
            <span class="grow">
              ${allowed ? "May" : "May not"} ${this._renderRequest(request)}
            </span>
            <span class="answers">
              <button class="text" @click=${() => this._decide(device, request, !allowed)}>
                ${allowed ? "Don't allow" : "Allow"}
              </button>
              <button
                class="icon"
                title="Forget this answer"
                aria-label="Forget this answer"
                @click=${() => this._decide(device, request, null)}
              >
                ${icon("close")}
              </button>
            </span>
          </li>`,
        )}
      </ul>
    </section>`;
  }

  // What a device controls without Home Assistant

  // Of the device of this page only what it is, and of another one also its name
  _entityName(mac, key, own) {
    const device = this._data.devices.find((d) => d.mac === mac);
    if (!device) return macWithColons(mac);
    const name = device.entities.find((e) => e.key === key)?.name ?? key;
    return device === own ? name : `${this._name(device)}: ${name}`;
  }

  // What can start a link: each event, both states of a binary sensor, and a value that
  // goes above or below a limit
  _triggers(device) {
    const version = this._bridge(device.bridge)?.health.links_version ?? 1;
    return device.entities.flatMap((e) => {
      const from = {
        device, key: e.key, kind: e.trigger, unit: e.unit, deviceClass: e.device_class, entity: e,
      };
      if (e.trigger === "event") {
        return e.event_types.map((when) => ({ ...from, when, name: `${e.name}: ${when}` }));
      }
      if (version < 2) return [];
      if (e.trigger === "state") {
        return ["on", "off"].map((when) => ({
          ...from,
          when,
          name: `${e.name}: ${this._stateName(e, when)}`,
        }));
      }
      if (e.trigger === "value") {
        return ["above", "below"].map((when) => ({ ...from, when, name: `${e.name} goes ${when}` }));
      }
      return [];
    });
  }

  // As Home Assistant calls it, such as Detected for a motion sensor
  _stateName(entity, state) {
    const of = (kind) =>
      this.hass.localize?.(`component.binary_sensor.entity_component.${kind}.state.${state}`);
    return (of(entity?.device_class ?? "_") || of("_") || state).toLowerCase();
  }

  // How a sensor is now, and when a button last did this. So you see if a limit is near.
  _stateNow(entity, when) {
    const state = this.hass.states[entity?.entity_id];
    if (!state || ["unknown", "unavailable"].includes(state.state)) return "";
    if (entity.trigger === "event") {
      if (state.attributes.event_type !== when) return "";
      return `Last time ${ago(state.state, this._now).toLowerCase()}`;
    }
    return `Now ${this.hass.formatEntityState(state).toLowerCase()}`;
  }

  _renderStateIcon(entity, other) {
    const state = this.hass.states[entity?.entity_id];
    return state
      ? html`<ha-state-icon .hass=${this.hass} .stateObj=${state}></ha-state-icon>`
      : icon(other);
  }

  _controls(device) {
    return device.entities
      .filter((e) => e.commands?.length)
      .map((e) => ({
        device,
        key: e.key,
        commands: [...e.commands, ...(e.values?.position ? ["POSITION"] : [])],
        values: e.values ?? {},
        name: e.name,
        entity: e,
      }));
  }

  _onSameBridge(device) {
    return this._byName(
      this._data.devices.filter((d) => d !== device && d.bridge === device.bridge),
    );
  }

  // What is added paused stays in Home Assistant, and the bridge doesn't do it for now
  _changeLinks(bridge, remove, add, paused = false) {
    return this._call("change_links", {
      bridge: bridge.name,
      remove: remove.map(plainLink),
      add: add.map(plainLink),
      paused: Boolean(paused),
    });
  }

  // The bridge does it now, as if the button was pressed. So nobody has to walk there, or
  // wait for a sensor.
  async _tryLinks(bridge, links) {
    const id = JSON.stringify(links.map(plainLink));
    this._trying = id;
    let message;
    try {
      const { results } = await this._call("try_links", {
        bridge: bridge.name,
        links: links.map(plainLink),
      });
      message = this._tryMessage(links, results);
    } catch (error) {
      message = error.message;
    }
    if (this._trying === id) this._trying = undefined;
    this._fire("hass-notification", { message });
  }

  _tryMessage(links, results) {
    const at = results.reduce((worst, r, i) => (resultRank(r) < resultRank(results[worst]) ? i : worst), 0);
    const [link, result] = [links[at], results[at]];
    if (result === "no_answer") return "The bridge did not answer. Check that it is online.";
    if (result === "unknown") {
      return "The bridge doesn't do this by itself yet. Wait a moment, and try again.";
    }
    if (isLinkFailure(result)) {
      return `${linkFailure(result, this._entityName(link.target, link.control))}.`;
    }
    if (result === "nothing") return "There was nothing to do, because the light is off.";
    return splitCommand(link.command).seconds === null
      ? "The bridge did this now."
      : "The bridge did this now, and it ends as it always does.";
  }

  async _changeLinksNow(bridge, remove, add, paused = false) {
    try {
      await this._changeLinks(bridge, remove, add, paused);
      return true;
    } catch (error) {
      this._fire("hass-notification", { message: error.message });
      return false;
    }
  }

  async _removeLinks(bridge, links) {
    if (!(await this._changeLinksNow(bridge, links, []))) return;
    // To add one again says that its device is still the same, and only the user knows that
    const canUndo = links.every((link) => !link.new_key);
    const undo = () => this._changeLinksNow(bridge, [], links, links[0].paused);
    this._fire("hass-notification", {
      message: "Removed from direct control",
      duration: 8000,
      ...(canUndo ? { action: { text: "Undo", action: undo } } : {}),
    });
  }

  // One row for everything that does the same after the same thing has happened
  _linkRows(device, bridge) {
    const rows = new Map();
    for (const link of bridge?.links ?? []) {
      const { source, trigger, when, command, works, new_key: newKey, paused } = link;
      const id = JSON.stringify([source, trigger, when, command, works, newKey, paused]);
      rows.set(id, [...(rows.get(id) ?? []), link]);
    }
    // By device and by what happens, so that a row stays where it is when it is turned off
    const place = ([{ source, trigger, when, command }]) => {
      const from = this._data.devices.find((d) => d.mac === source);
      return [from ? this._name(from) : source, trigger, when, command];
    };
    const inOrder = (a, b) => {
      const [x, y] = [place(a), place(b)];
      const at = x.findIndex((part, i) => part !== y[i]);
      return at < 0 ? 0 : x[at].localeCompare(y[at], undefined, { numeric: true });
    };
    // On the page of a device, only what it starts and what it does
    return [...rows.values()]
      .filter(
        (links) =>
          !device || links.some(({ source, target }) => [source, target].includes(device.mac)),
      )
      .sort(inOrder);
  }

  // The first page has everything that a bridge does by itself
  _renderAllLinks(bridge) {
    const rows = this._linkRows(undefined, bridge);
    if (!rows.length) return nothing;
    const of = this._data.bridges.length > 1 ? ` of ${this._bridgeName(bridge)}` : "";
    const shown = this._allLinks ? rows : rows.slice(0, LINK_ROWS);
    return html`<section class="card requests">
      <div class="heading">
        <h2 class="grow">Direct control${of}</h2>
        ${bridge.health.max_links
          ? html`<button @click=${() => (this._dialog = { kind: "link", bridge: bridge.name })}>
              ${icon("plus")} Add
            </button>`
          : nothing}
      </div>
      <ul>
        ${shown.map((links) => this._renderLinkRow(undefined, bridge, links))}
      </ul>
      ${rows.length > shown.length
        ? html`<button class="text more" @click=${() => (this._allLinks = true)}>
            Show all ${rows.length}
          </button>`
        : nothing}
    </section>`;
  }

  _renderLinks(device, bridge) {
    const rows = this._linkRows(device, bridge);
    const starts = this._triggers(device).length > 0;
    const obeys = this._controls(device).length > 0;
    const others = this._onSameBridge(device);
    const canAdd =
      bridge?.health.max_links &&
      ((starts && others.some((d) => this._controls(d).length)) ||
        (obeys && others.some((d) => this._triggers(d).length)));
    // Only a device with a button needs to know what is missing
    const hasEvents = device.entities.some((e) => e.trigger === "event");
    if (!canAdd && !hasEvents && !rows.length) return nothing;
    let hint = nothing;
    if (!bridge?.health.max_links) {
      hint = "Update the bridge to let this device control a light without Home Assistant.";
    } else if (hasEvents && !canAdd) {
      hint =
        "This device could control a light, a switch, a fan or a blind without Home Assistant. No other device on its bridge has one yet.";
    } else if (!rows.length) {
      hint = starts
        ? "Let this device control a light, a switch, a fan or a blind without Home Assistant."
        : "Let a button or a sensor control this device without Home Assistant.";
    }
    return html`<section class="card requests">
      <div class="heading">
        <h2 class="grow">Direct control</h2>
        ${canAdd
          ? html`<button
              @click=${() => (this._dialog = { kind: "link", mac: device.mac, bridge: bridge.name })}
            >
              ${icon("plus")} Add
            </button>`
          : nothing}
      </div>
      ${rows.length
        ? html`<ul>
            ${rows.map((links) => this._renderLinkRow(device, bridge, links))}
          </ul>`
        : nothing}
      ${hint === nothing
        ? nothing
        : html`<p class="hint">
            ${hint}
            ${canAdd ? "The bridge does it, so it also works while Home Assistant restarts." : nothing}
            <a href="${DOCS}/direct-control" target="_blank" rel="noreferrer">More about it</a>
          </p>`}
    </section>`;
  }

  _renderLinkRow(device, bridge, links) {
    const [link] = links;
    const { command, percent, kelvin, color, speed, position, seconds } = splitCommand(link.command);
    const [, does, , again] = COMMANDS[command] ?? [, command];
    const how = [
      percent === undefined ? "" : `${percent}%`,
      kelvin === undefined ? "" : `${kelvin} K`,
      speed === undefined ? "" : `speed ${speed}`,
    ].filter(Boolean);
    const find = (mac, key) =>
      this._data.devices.find((d) => d.mac === mac)?.entities.find((e) => e.key === key);
    const source = this._data.devices.find((d) => d.mac === link.source);
    const entity = find(link.source, link.trigger);
    let when = link.when;
    let end = seconds ? `after ${linkDelay(seconds)}` : "when that ends";
    if (entity?.trigger === "state") {
      when = this._stateName(entity, link.when);
      if (seconds) end = `${linkDelay(seconds)} after that ends`;
    } else if (entity?.trigger === "value") {
      const limits = splitLimits(link.when);
      when = `${limits.side} ${withUnit(limits.begin, entity.unit)}`;
      end = `${limits.side === "above" ? "below" : "above"} ${withUnit(limits.end, entity.unit)}`;
      if (seconds) end += `, ${linkDelay(seconds)} later`;
    }
    // What the bridge said last about one of them, and the worst of that
    const said = links.map((l) => l.last).filter(Boolean);
    const last = said.reduce((a, b) => (!a || b.at > a.at ? b : a), undefined);
    const failed = links
      .filter((l) => l.last && isLinkFailure(l.last.result))
      .sort((a, b) => resultRank(a.last.result) - resultRank(b.last.result))[0];
    const ran = { ran: "Ran", back: "Ended", nothing: "Had nothing to do" }[last?.result];
    // A button says when it was pressed, which is the same once the bridge says that it ran
    const now = link.works && !(ran && entity?.trigger === "event") ? this._stateNow(entity, link.when) : "";
    const canTry = link.works && !link.paused && (bridge.health.links_version ?? 1) >= RESULTS_VERSION;
    const tryId = JSON.stringify(links.map(plainLink));
    let problem = "";
    if (link.new_key) {
      problem = `${source ? this._name(source) : "The device"} was paired again. Is it still the same device?`;
    } else if (!link.works) {
      problem = "This doesn't work any more. One of the devices has changed.";
    } else if (link.paused) {
      problem = "Turned off for now";
    } else {
      // Then nothing starts it, or the light doesn't hear of it
      const silent = [link.source, ...links.map((l) => l.target)]
        .map((mac) => this._data.devices.find((d) => d.mac === mac))
        .find((d) => d && this._isQuiet(d));
      if (silent) {
        problem = `${this._name(silent)} is silent, so this does nothing until it is back.`;
      } else if (failed) {
        const name = this._entityName(failed.target, failed.control, device);
        problem = `${ago(failed.last.at, this._now)}, ${linkFailure(failed.last.result, name)}.`;
      }
    }
    const between = (i) => (i === 0 ? "" : i === links.length - 1 ? " and " : ", ");
    const turn = (event) => {
      // Back to what Lit knows, so that it sees every change
      event.target.checked = !link.paused;
      this._changeLinksNow(bridge, links, links, !link.paused);
    };
    return html`<li class="link ${link.new_key ? "asks" : ""} ${link.paused ? "paused" : ""}">
      <div class="rule grow">
        <span class="side">
          ${link.works
            ? this._renderStateIcon(entity, "gesture-tap")
            : html`<span class="tint warn">${icon("link-variant-off")}</span>`}
          <span>
            <b>${this._entityName(link.source, link.trigger, device)}</b> ${when}
            ${now ? html`<small>${now}</small>` : nothing}
          </span>
        </span>
        ${icon("arrow-right")}
        <span class="side">
          ${this._renderStateIcon(find(link.target, link.control), "lightbulb-outline")}
          <span>
            ${does}
            ${links.map(
              (l, i) => html`${between(i)}<b>${this._entityName(l.target, l.control, device)}</b>`,
            )}${how.length ? ` at ${how.join(", ")}` : nothing}
            ${position === undefined ? nothing : `to ${position}%`}
            ${color === undefined
              ? nothing
              : html`in
                  <span
                    class="swatch"
                    role="img"
                    aria-label="the color ${color}"
                    title=${color}
                    style="background: ${color}"
                  ></span>`}
            ${seconds === null ? nothing : html`<small>${again} ${end}</small>`}
            ${command === "NEXT" ? html`<small>The next one with each press</small>` : nothing}
            ${ran && !link.paused && !failed
              ? html`<small class="last">${ran} ${ago(last.at, this._now).toLowerCase()}</small>`
              : nothing}
          </span>
        </span>
        ${problem ? html`<small class="problem">${problem}</small>` : nothing}
      </div>
      <span class="answers">
        ${link.new_key
          ? html`<button
              class="text"
              @click=${() => this._changeLinksNow(bridge, links, links, link.paused)}
            >
              Use again
            </button>`
          : nothing}
        ${link.works
          ? html`<input
                type="checkbox"
                role="switch"
                class="switch"
                aria-label="On"
                title=${link.paused ? "Turn on again" : "Turn off for now"}
                .checked=${!link.paused}
                @change=${turn}
              />
              ${canTry
                ? this._renderIconButton(
                    "play",
                    "Try it now",
                    () => this._tryLinks(bridge, links),
                    "",
                    this._trying === tryId,
                  )
                : nothing}
              ${this._renderIconButton("pencil", "Change", () => {
                this._dialog = this._linkDialog(device, bridge, links);
              })}`
          : nothing}
        ${this._renderIconButton("close", "Remove", () => this._removeLinks(bridge, links))}
      </span>
    </li>`;
  }

  // The dialog with what the links of a row have. On the first page, it is for no device
  _linkDialog(device, bridge, links) {
    const [link] = links;
    const { command, percent, kelvin, color, speed, position, seconds } = splitCommand(link.command);
    const source = this._data.devices.find((d) => d.mac === link.source);
    let tint;
    if (kelvin !== undefined) tint = "white";
    if (color !== undefined) tint = "color";
    const dialog = {
      kind: "link", mac: device?.mac, bridge: bridge.name, links, command, percent, seconds,
      tint, kelvin, color, speed, position,
      paused: link.paused,
      from: `${link.source} ${link.trigger} ${link.when}`,
      to: links.map((l) => `${l.target} ${l.control}`),
    };
    if (seconds && !LINK_DELAYS.includes(seconds)) Object.assign(dialog, ownDelay(seconds));
    if (source?.entities.find((e) => e.key === link.trigger)?.trigger !== "value") return dialog;
    const { side, begin, end } = splitLimits(link.when);
    return { ...dialog, from: `${link.source} ${link.trigger} ${side}`, begin, end };
  }

  _renderLinkDialog(dialog) {
    const device = this._dialogDevice(dialog);
    const bridge = this._bridge(device?.bridge ?? dialog.bridge);
    if (!bridge || (dialog.mac && !device)) return this._renderGone();
    // The device of the page comes first
    const all = device
      ? [device, ...this._onSameBridge(device)]
      : this._byName(this._data.devices.filter((d) => d.bridge === bridge.name));
    const controlsFor = (source) =>
      all.filter((d) => d !== source).flatMap((d) => this._controls(d));
    // On its page, what this device starts elsewhere, and what starts something here
    const hasOwn = !device || this._controls(device).length > 0;
    const triggers = all
      .flatMap((d) => this._triggers(d))
      .filter((t) => (t.device === device || hasOwn) && controlsFor(t.device).length);
    if (!triggers.length) return this._renderGone();
    const idOf = (t) => `${t.device.mac} ${t.key} ${t.when}`;
    const trigger = triggers.find((t) => idOf(t) === dialog.from) ?? triggers[0];
    const controls = controlsFor(trigger.device);
    // One or more, which all do the same. Without a choice, it is the only one that fits
    const placeOf = (c) => `${c.device.mac} ${c.key}`;
    const here = controls.filter((c) => c.device === device);
    const usual = [here, controls].find((list) => list.length === 1) ?? [];
    const chosen = dialog.to ? controls.filter((c) => dialog.to.includes(placeOf(c))) : usual;
    // Toggling and dimming are for a button. What follows a sensor has to know what it does
    const version = bridge.health.links_version ?? 1;
    const isOffered = (c) =>
      (trigger.kind === "event" || !["TOGGLE", "NEXT", ...DIMMING].includes(c)) &&
      (version >= 2 || !DIMMING.includes(c)) &&
      (version >= ONE_BUTTON_VERSION || c !== "NEXT");
    const shared = (list) =>
      (list[0]?.commands ?? []).filter(
        (c) => isOffered(c) && list.every((other) => other.commands.includes(c)),
      );
    const commands = shared(chosen);
    const command = commands.includes(dialog.command) ? dialog.command : commands[0];
    // A light and a blind have nothing that both can do
    const fits = (c) => chosen.includes(c) || shared([...chosen, c]).length > 0;
    const canDim = command === "ON" && chosen.every((c) => c.commands.includes(DIMMING[0]));
    const percent = canDim ? dialog.percent : undefined;
    // What all of them can be set to, from the lowest to the highest that every one takes
    const range = (name) => {
      const all = chosen.map((c) => c.values[name]);
      if (!all.length || all.includes(undefined)) return undefined;
      return [Math.max(...all.map(([low]) => low)), Math.min(...all.map(([, high]) => high))];
    };
    const mireds = command === "ON" ? range("color_temp") : undefined;
    const tints = [
      undefined,
      ...(mireds ? ["white"] : []),
      ...(command === "ON" && range("color") ? ["color"] : []),
    ];
    const tint = tints.includes(dialog.tint) ? dialog.tint : undefined;
    // Rounded as the values themselves, or the field could refuse what is set already
    const kelvins = mireds && [toKelvin(mireds[1]), toKelvin(mireds[0])];
    const kelvin = tint === "white" ? dialog.kelvin : undefined;
    const color = tint === "color" ? (dialog.color ?? "#ffffff") : undefined;
    // Fans count their speeds differently, so one field is only for those that count alike
    const speeds = command === "ON" ? range("speed") : undefined;
    const sameSpeeds = speeds && chosen.every((c) => c.values.speed[1] === speeds[1]);
    const speed = sameSpeeds ? dialog.speed : undefined;
    const position = command === "POSITION" ? dialog.position : undefined;

    const canEnd =
      Boolean(COMMANDS[command]?.[2]) && version >= (command === "TOGGLE" ? ONE_BUTTON_VERSION : 2);
    const isPresence = PRESENCE.includes(trigger.deviceClass) && trigger.when === "on";
    let usualSeconds = isPresence ? 300 : null;
    if (trigger.kind === "value") usualSeconds = 0;
    let seconds = dialog.seconds === undefined ? usualSeconds : dialog.seconds;
    if (!canEnd || (trigger.kind === "event" && seconds === 0)) seconds = null;
    const ends = seconds !== null;
    // A time that is not in the list
    const isOwn = ends && Boolean(dialog.own);
    const unitSize = dialog.unit ?? 60;
    if (isOwn) seconds = dialog.amount === undefined ? NaN : Math.round(dialog.amount * unitSize);
    const unit = trigger.unit ? ` (${trigger.unit})` : "";
    const begin = dialog.begin;
    const end = dialog.end ?? (begin === undefined ? undefined : usualEnd(trigger.when, begin, trigger.unit));
    const when = trigger.kind === "value" ? `${trigger.when} ${begin} ${end}` : trigger.when;

    const change = (fields) => (this._dialog = { ...this._dialog, ...fields });
    const named = (item) =>
      item.device === device ? item.name : `${this._name(item.device)}: ${item.name}`;
    const choose = (label, options, chosen, text, pick) => html`<label class="field">
      <span>${label}</span>
      <select
        ?disabled=${dialog.busy}
        @change=${(e) => {
          const picked = options[e.target.selectedIndex];
          // Back to what Lit knows, so that it sees every change
          e.target.selectedIndex = options.indexOf(chosen);
          change(pick(picked));
        }}
      >
        ${options.map((o) => html`<option .selected=${o === chosen}>${text(o)}</option>`)}
      </select>
    </label>`;
    const ask = (label, value, limits, pick) => html`<label class="field">
      <span>${label}</span>
      <input
        type="number"
        step=${limits.step ?? "any"}
        ?required=${!limits.optional}
        placeholder=${limits.optional ?? nothing}
        min=${limits.min ?? nothing}
        max=${limits.max ?? nothing}
        .value=${value === undefined ? "" : String(value)}
        ?disabled=${dialog.busy}
        @change=${(e) => change(pick(e.target.value === "" ? undefined : Number(e.target.value)))}
      />
    </label>`;
    const chips = (label, id, options, chosen, text, pick) => html`<div>
      <span class="legend" id=${id}>${label}</span>
      <div class="chips" role="group" aria-labelledby=${id}>
        ${options.map(
          (o) =>
            html`<button
              type="button"
              aria-pressed=${o === chosen}
              ?disabled=${dialog.busy}
              @click=${() => change(pick(o))}
            >
              ${text(o)}
            </button>`,
        )}
      </div>
    </div>`;

    // Under the name of its device, if there is more than one
    const byDevice = all
      .map((d) => [d, triggers.filter((t) => t.device === d)])
      .filter(([, list]) => list.length);
    const options = (list) =>
      list.map((t) => html`<option value=${idOf(t)} .selected=${t === trigger}>${t.name}</option>`);
    const pickTrigger = (e) => {
      const from = e.target.value;
      // Back to what Lit knows, so that it sees every change
      e.target.value = idOf(trigger);
      change({ from, begin: undefined, end: undefined, seconds: undefined, own: false });
    };
    const pickControl = (control, isOn) =>
      change({
        to: controls.filter((c) => (c === control ? isOn : chosen.includes(c))).map(placeOf),
        command,
      });

    const delays = trigger.kind === "event" ? LINK_DELAYS : [0, ...LINK_DELAYS];
    const delayLabel = { event: "After", state: "After that ends", value: "After that" }[trigger.kind];
    const delayText = (s) => {
      if (s === "own") return "Another time";
      return s ? linkDelay(s) : "At once";
    };
    const pickDelay = (s) =>
      s === "own" ? { own: true, ...ownDelay(seconds) } : { own: false, seconds: s };
    const again = COMMANDS[command]?.[2];
    const startEnd = () => {
      if (ends) return {};
      return { seconds: trigger.kind === "event" ? 300 : (usualSeconds ?? 0), own: false };
    };
    const otherSide = trigger.when === "above" ? "below" : "above";
    const now = trigger.kind === "value" ? this._stateNow(trigger.entity) : "";
    let endHint = "";
    if (ends && trigger.kind === "event") {
      const stays = { ON: " What is on already stays on.", OFF: " What is off already stays off." };
      endHint =
        command === "TOGGLE"
          ? "A press turns it on for this time. A press while it is on turns it off at once."
          : `If it happens again, the time starts again.${stays[command] ?? ""}`;
    } else if (ends) {
      endHint = "If the sensor falls silent, that counts as the end.";
    } else if (trigger.kind === "value" && end !== undefined) {
      endHint = `It happens again only after the value was ${otherSide} ${withUnit(end, trigger.unit)} in between.`;
    }
    // The bridge keeps one answer to the same thing for each control
    const placed = (l) => [l.source, l.trigger, l.when, l.target, l.control].join(" ");
    const edited = (dialog.links ?? []).map(placed);
    const taken = (bridge.links ?? []).filter((l) => !edited.includes(placed(l))).map(placed);
    const replaced = chosen.filter((c) =>
      taken.includes(placed({
        source: trigger.device.mac, trigger: trigger.key, when, target: c.device.mac, control: c.key,
      })),
    );

    const save = (submit) => {
      submit.preventDefault();
      this._run(async () => {
        const links = chosen.map((control) => ({
          source: trigger.device.mac,
          trigger: trigger.key,
          when,
          target: control.device.mac,
          control: control.key,
          command: joinCommand({
            command,
            percent,
            mireds: kelvin && Math.min(mireds[1], Math.max(mireds[0], Math.round(1e6 / kelvin))),
            color,
            speed,
            position,
            seconds,
          }),
        }));
        await this._changeLinks(bridge, dialog.links ?? [], links, dialog.paused);
        return undefined;
      });
    };
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Direct control</h2>
      <label class="field">
        <span>When this happens</span>
        <select ?disabled=${dialog.busy} @change=${pickTrigger}>
          ${byDevice.length === 1 && byDevice[0][0] === device
            ? options(triggers)
            : byDevice.map(
                ([d, list]) => html`<optgroup label=${this._name(d)}>${options(list)}</optgroup>`,
              )}
        </select>
      </label>
      ${trigger.kind === "value"
        ? html`${ask(`${capital(trigger.when)}${unit}`, begin, {}, (n) => ({
              begin: n,
              end: undefined,
            }))}
            ${now ? html`<p class="hint">${now}</p>` : nothing}`
        : nothing}
      <div>
        <span class="legend" id="link-controls">Control this</span>
        <div class="picks" role="group" aria-labelledby="link-controls">
          ${controls.map(
            (c) =>
              html`<label class="pick" title=${fits(c) ? "" : "It can't do the same as the others"}>
                <input
                  type="checkbox"
                  .checked=${chosen.includes(c)}
                  ?disabled=${dialog.busy || !fits(c)}
                  @change=${(e) => pickControl(c, e.target.checked)}
                />
                ${this._renderStateIcon(c.entity, "lightbulb-outline")}
                <span class="grow">${named(c)}</span>
              </label>`,
          )}
        </div>
      </div>
      ${chosen.length
        ? chips("Do this", "link-command", commands, command, (c) => COMMANDS[c]?.[0] ?? c, (c) => ({
            command: c,
          }))
        : nothing}
      ${canDim
        ? ask("Brightness (%)", percent, { min: 1, max: 100, optional: "As it was" }, (n) => ({
            percent: n,
          }))
        : nothing}
      ${tints.length > 1
        ? choose(
            "Light color",
            tints,
            tint,
            (t) => ({ white: "Warm or cold white", color: "A color" })[t] ?? "As it was",
            (t) =>
              t === "white"
                ? { tint: t, kelvin: dialog.kelvin ?? Math.min(kelvins[1], Math.max(kelvins[0], 2700)) }
                : { tint: t },
          )
        : nothing}
      ${tint === "white"
        ? html`${ask(
              "Color temperature (K)",
              kelvin,
              { min: kelvins[0], max: kelvins[1], step: 1 },
              (n) => ({ kelvin: n }),
            )}
            <p class="hint">A low number is warm, as a candle with 2000. Daylight has 6500.</p>`
        : nothing}
      ${tint === "color"
        ? html`<label class="field">
            <span>Pick the color</span>
            <input
              type="color"
              .value=${color}
              ?disabled=${dialog.busy}
              @change=${(e) => change({ color: e.target.value })}
            />
          </label>`
        : nothing}
      ${sameSpeeds
        ? ask(
            `Speed (${speeds[0]} to ${speeds[1]})`,
            speed,
            { min: speeds[0], max: speeds[1], step: 1, optional: "As it was" },
            (n) => ({ speed: n }),
          )
        : nothing}
      ${command === "POSITION"
        ? html`${ask("Position (%)", position, { min: 0, max: 100, step: 1 }, (n) => ({
              position: n,
            }))}
            <p class="hint">0% is closed, and 100% is open.</p>`
        : nothing}
      ${command === "NEXT"
        ? html`<p class="hint">
            ${commands.includes("STOP")
              ? "Each press does the next of open, stop, close and stop."
              : "Each press opens it or closes it, in turn."}
          </p>`
        : nothing}
      ${canEnd
        ? chips("And then", "link-end", [null, again], ends ? again : null, (o) => o ?? "Nothing", (o) =>
            o ? startEnd() : { seconds: null, own: false },
          )
        : nothing}
      ${ends && trigger.kind === "value"
        ? ask(
            `${capital(otherSide)}${unit}`,
            end,
            trigger.when === "above" ? { max: begin } : { min: begin },
            (n) => ({ end: n }),
          )
        : nothing}
      ${ends ? choose(delayLabel, [...delays, "own"], isOwn ? "own" : seconds, delayText, pickDelay) : nothing}
      ${isOwn
        ? html`<div class="pair">
            ${ask(
              "How long",
              dialog.amount,
              { min: 1, max: Math.floor(MAX_LINK_DELAY / unitSize), step: 1 },
              (n) => ({ amount: n }),
            )}
            ${choose(
              "Unit",
              LINK_UNITS,
              LINK_UNITS.find(([size]) => size === unitSize),
              ([, name]) => capital(name),
              ([size]) => ({ unit: size }),
            )}
          </div>`
        : nothing}
      ${endHint ? html`<p class="hint">${endHint}</p>` : nothing}
      ${replaced.map(
        (c) => html`<p class="hint">
          ${named(c)} already does something else when this happens. This takes its place.
        </p>`,
      )}
      ${chosen
        .filter((c) => !c.device.awake)
        .map(
          (c) => html`<p class="hint">
            ${this._name(c.device)} seems to sleep. It does this only if it wakes up within a minute.
          </p>`,
        )}
      <p class="hint">
        ${dialog.paused
          ? "This is turned off for now, and stays off."
          : "The bridge does this by itself. If an automation already does the same, turn it off, or both will act."}
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy || !command}>
          ${dialog.links ? "Save" : "Add"}
        </button>
      </div>
    </form>`;
  }

  // One device

  _renderDevice(device) {
    const battery = this._battery(device);
    const bridge = this._bridge(device.bridge);
    const via = this._via(device);
    const near = this._nextRelay(device);
    const rssi = this._rssi(device);
    const strength = rssi === null ? null : signal(rssi);
    // After its start, a bridge waits for enough packets before it says how many get lost
    const missing = device.rssi === null ? "Unknown" : "Measuring";
    // Without a relay, there is only one way
    const canChoose = device.connection || this._relaysFor(device).length > 0;
    const loss = device.loss === null ? missing : `${device.loss}%`;
    const manyBridges = this._data.bridges.length > 1 && bridge;
    const direct = manyBridges ? this._bridgeName(bridge) : "Bridge";
    const facts = [
      [
        near ? `Signal at ${near}` : "Signal",
        strength ? `${strength.word}, ${rssi} dBm` : via ? "Not measured" : "Unknown",
        strength?.tone === "good" ? "" : strength?.tone,
      ],
      ["Packet loss", loss, lossTone(device.loss)],
      ["Connected through", this._viaText(device) ?? (device.route ? direct : "Unknown")],
      canChoose && ["Connection", this._connectionText(device)],
      battery !== null && ["Battery", `${battery}%`, battery < LOW_BATTERY ? "bad" : ""],
      device.awake_ms && ["Awake", awakeText(device)],
      (device.update || device.sw_version) && [
        "Firmware",
        device.update ? this._version(device.update.installed) : device.sw_version,
      ],
      ["espnow2mqtt", device.library || "Unknown"],
      ["Address", macWithColons(device.mac)],
      manyBridges && (via || !device.route) && ["Bridge", this._bridgeName(bridge)],
    ].filter(Boolean);
    const takesFiles = Boolean(device.update && this._data.firmware_key);
    const firmwareFirst = takesFiles && this._needsFirmware(device);
    const activity = this._data.activity.filter((a) => a.mac === device.mac);
    let tone = "good";
    if (this._isQuiet(device)) tone = "warn";
    else if (!device.last_seen || !bridge?.online) tone = "idle";
    return html`
      ${bridge && !bridge.online
        ? this._renderAlert("bad", "The bridge is offline, so nothing new arrives from this device.")
        : nothing}
      ${this._problems(device)
        .filter(({ update }) => !update) // the card for the update says it
        .map(({ tone, text, symbol }) => this._renderAlert(tone, text, symbol))}
      ${this._renderRequests([device])} ${this._renderBefore(device)}
      ${this._renderBuild(device)} ${this._renderUpdate(device, bridge)}
      <section class="card device">
        <div class="heading">
          <span class="badge ${tone}">${icon("chip")}</span>
          <div class="grow">
            <h2>${device.model || "Device"}</h2>
            <p class="status">
              <span class="dot ${tone}"></span>
              ${[
                device.last_seen
                  ? `Seen ${ago(device.last_seen, this._now).toLowerCase()}`
                  : "Not seen yet",
                this._area(device),
              ]
                .filter(Boolean)
                .join(" · ")}
            </p>
          </div>
          <div class="icons">
            ${this._identify(device)
              ? this._renderIconButton("crosshairs-question", "Show which one it is", () =>
                  this._showWhichOne(device),
                )
              : nothing}
            ${device.device_id
              ? html`${this._renderIconButton("pencil-outline", "Edit", () =>
                    this._openRename(device.device_id, this._name(device), device.name),
                  )}
                  ${this._renderDeviceLink(device.device_id)}`
              : nothing}
            ${this._renderIconButton("swap-horizontal", "Replace", () =>
              this._openReplaceDevice(device.mac),
            )}
            ${this._renderIconButton(
              "delete-outline",
              "Forget",
              () => (this._dialog = { kind: "forget", mac: device.mac, phase: "ask" }),
              "danger",
            )}
          </div>
        </div>
        <dl class="facts">
          ${facts.map(
            ([term, value, tone]) =>
              html`<div><dt>${term}</dt><dd class=${tone || ""}>${value}</dd></div>`,
          )}
        </dl>
        ${via && rssi === null
          ? html`<p class="hint">${this._whyNoSignal(device, "this device")}</p>`
          : nothing}
        ${bridge?.online
          ? html`<div class="buttons">
              <button class="text" @click=${() => this._openPlace(device.mac)}>
                Find a good place
              </button>
              ${canChoose
                ? html`<button
                    class="text"
                    @click=${() => (this._dialog = { kind: "connection", mac: device.mac })}
                  >
                    Change connection
                  </button>`
                : nothing}
            </div>`
          : nothing}
        ${this._renderNewerVersion(device)}
      </section>
      ${firmwareFirst ? this._renderFirmware(device, bridge) : nothing}
      <section class="card values">
        <div class="heading"><h2>Values and controls</h2></div>
        ${device.entities.length
          ? html`<ul>
              ${device.entities.map((entity) => this._renderEntity(entity))}
            </ul>`
          : html`<p class="hint">This device has no values.</p>`}
      </section>
      ${takesFiles && !firmwareFirst ? this._renderFirmware(device, bridge) : nothing}
      ${this._renderBatteryLife(device)} ${this._renderLinks(device, bridge)}
      ${takesFiles ? nothing : this._renderFirmwareSetup(device)} ${this._renderDecisions(device)}
      ${this._renderLog(device)} ${this._renderActivity(activity)}
    `;
  }

  _renderBatteryLife(device) {
    if (!device.awake_ms || !(device.wakes_every || device.interval)) return nothing;
    const life = batteryLife(device);
    const { capacity, sleep_current: current } = device.battery ?? {};
    const awake = life && Math.round(life.awake * 100);
    return html`<section class="card">
      <div class="heading">
        <h2 class="grow">
          ${life ? `Its battery lasts ${lifeText(life.days)}` : "How long does its battery last?"}
        </h2>
        <button
          class=${life ? "text" : "primary"}
          @click=${() => (this._dialog = { kind: "battery", mac: device.mac })}
        >
          ${life ? "Change" : "Estimate"}
        </button>
      </div>
      <p class="hint">
        ${life
          ? html`This is an estimate for a full lithium battery with ${capacity} mAh and ${current} µA
              in deep sleep. The device uses ${awake}% of its power while it is awake, and
              ${100 - awake}% in deep sleep.
              ${awake >= 50
                ? "To make it last longer, let the device sleep for longer or wake for a shorter time."
                : "To make it last longer, use a board that needs less in deep sleep."}
              <a href="${DOCS}/battery#make-the-battery-last" target="_blank" rel="noreferrer"
                >More about it</a
              >`
          : "Say which battery the device has, to see about how many months that is."}
      </p>
    </section>`;
  }

  _renderBatteryDialog(dialog) {
    const device = this._dialogDevice(dialog);
    if (!device) return this._renderGone();
    const save = (event) => {
      event.preventDefault();
      const [capacity, sleepCurrent] = ["#capacity", "#sleep-current"].map(
        (id) => this.renderRoot.querySelector(id).valueAsNumber,
      );
      this._run(async () => {
        await this._call("set_battery", { mac: device.mac, capacity, sleep_current: sleepCurrent });
        return undefined;
      });
    };
    const { capacity, sleep_current: current } = device.battery ?? {};
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Battery of ${this._name(device)}</h2>
      <label class="field">
        <span>Capacity (mAh)</span>
        <input
          id="capacity"
          type="number"
          min="1"
          max="1000000"
          required
          .defaultValue=${capacity ?? ""}
          autofocus
        />
      </label>
      <label class="field">
        <span>Current in deep sleep (µA)</span>
        <input
          id="sleep-current"
          type="number"
          min="1"
          max="1000000"
          required
          .defaultValue=${current ?? ""}
        />
      </label>
      <p class="hint">
        If you can't measure the current: a board that is made for a battery needs about 10 to 150 µA, and
        one with a power LED 5000 to 10000 µA.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy}>Save</button>
      </div>
    </form>`;
  }

  // A device that ESPHome's integration had over Wi-Fi is in Home Assistant twice
  _renderBefore({ mac, before }) {
    if (!before) return nothing;
    return html`<section class="card">
      <div class="heading">
        <h2 class="grow">This device was on Wi-Fi before</h2>
        <button class="primary" @click=${() => (this._dialog = { kind: "before", mac })}>
          Replace the old one
        </button>
      </div>
      <p class="hint">
        Home Assistant still has ${before.name} under ESPHome. This device can take over its entity
        IDs and its history, so your automations and dashboards work again.
      </p>
    </section>`;
  }

  // What can go wrong on an ESP8266, before every install on one
  _renderRisk(devices, withNames) {
    const names = devices.map((d) => this._name(d)).join(", ");
    return html`${this._renderAlert(
        "bad",
        html`<b>An ESP8266 can't go back to its old firmware.</b> ${withNames
          ? html`This is about ${names}.`
          : nothing}`,
      )}
      <p>It stays dead until you connect it to a computer over USB, if:</p>
      <ul class="names">
        <li>the new firmware crashes or can't reach the bridge</li>
        <li>the power fails while it installs the firmware, which takes some seconds</li>
      </ul>
      <p>
        Try new firmware on a device that you can reach easily, and don't update with a weak
        battery. <a href="${DOCS}/updates#esp8266" target="_blank" rel="noreferrer">More about it</a>
      </p>`;
  }

  // Installs at once, or after a warning if one of the devices is an ESP8266
  _askFirst(devices, install) {
    if (!devices.some(hasNoWayBack)) return install();
    this._dialog = { kind: "risk", macs: devices.map((d) => d.mac), install };
    return undefined;
  }

  _renderRiskDialog({ macs, install }) {
    const devices = this._data.devices.filter((d) => macs.includes(d.mac));
    const risky = devices.filter(hasNoWayBack);
    if (!risky.length) return this._renderGone();
    const where = devices.length === 1 ? this._name(devices[0]) : `${devices.length} devices`;
    return html`
      <h2 id="dialog-title">Install new firmware on ${where}?</h2>
      ${this._renderRisk(risky, devices.length > 1)}
      <div class="buttons">
        <button class="text" autofocus @click=${() => this._close()}>Cancel</button>
        <button
          class="danger"
          @click=${() => {
            this._close();
            install();
          }}
        >
          Install anyway
        </button>
      </div>
    `;
  }

  async _install(devices) {
    if (devices.length === 1) this._follows = devices[0].mac;
    try {
      await Promise.all(devices.map(({ mac }) => this._call("install", { mac })));
    } catch (error) {
      this._fire("hass-notification", { message: error.message });
    }
  }

  // One update is on the page of its device
  _renderUpdates(devices) {
    const found = this._byName(devices.filter((d) => this._canInstall(d)));
    if (found.length < 2) return nothing;
    const other = this._sameFirmware(found[0]);
    const isSame = other && found.every((d) => this._sameFirmware(d) === other);
    return html`<section class="card">
      <div class="heading">
        <h2 class="grow">
          ${isSame
            ? `Same firmware as ${this._name(other)}: install it on ${found.length} more?`
            : `Firmware to install on ${found.length} devices`}
        </h2>
        <button class="primary" @click=${() => this._askFirst(found, () => this._install(found))}>
          Install all
        </button>
      </div>
      <p class="hint">
        ${found.map((d) => this._name(d)).join(", ")}. Each bridge updates one device at a time, and
        a sleeping one when it next wakes.
      </p>
    </section>`;
  }

  // The device that this one has to wait for
  _updatesBefore({ mac, bridge }) {
    return this._data.devices.find(
      (d) => d.mac !== mac && d.bridge === bridge && d.update?.in_progress && d.update.percent !== null,
    );
  }

  _renderUpdate(device, bridge) {
    if (!this._hasUpdate(device)) return nothing;
    const { latest, in_progress: running, percent, problem } = device.update;
    if (running) {
      const first = this._updatesBefore(device);
      let text = first
        ? `It starts after the update of ${this._name(first)}.`
        : "It starts when the device next talks to the bridge.";
      if (percent !== null) text = `${percent}% sent. Keep the device powered, and don't move it.`;
      if (percent === 100) {
        text = "The device has it and restarts with it.";
        if (hasNoWayBack(device)) {
          text = this._now - Date.parse(device.last_seen) < BACK_AFTER
            ? "The device has it and installs it now. Don't turn its power off."
            : "The device has not come back since it got the firmware. If it stays away, install firmware over USB.";
        }
      }
      return html`<section class="card progress">
        <div class="heading"><h2>Installing ${this._version(latest)}</h2></div>
        <progress max="100" .value=${percent ?? 0} aria-label="Progress"></progress>
        <p class="hint" role="status">${text}</p>
      </section>`;
    }
    if (!this._waitsForInstall(device)) return nothing;
    const other = this._sameFirmware(device);
    let text = "It is signed for this device. The bridge sends it, and the device then restarts.";
    if (other) {
      text = `${this._name(other)} already has the new version, ${this._version(latest)}. The bridge sends it to this device too, which then restarts.`;
    }
    if (problem) text = `The last try failed. ${problem}.`;
    return html`<section class="card">
      <div class="heading">
        <h2 class="grow">
          ${other
            ? `Same firmware as ${this._name(other)}: install it here too?`
            : `Firmware to install: ${this._version(latest)}`}
        </h2>
        <button
          class="primary"
          ?disabled=${!bridge?.online}
          @click=${() => this._askFirst([device], () => this._install([device]))}
        >
          ${problem ? "Try again" : "Install"}
        </button>
      </div>
      <p class="hint">${text}</p>
    </section>`;
  }

  _openFirmwareKey(device) {
    this._dialog = { kind: "firmware-key", mac: device.mac };
  }

  _renderFirmwareSetup(device) {
    return html`<section class="card">
      <div class="heading">
        <h2 class="grow">Updates without a cable</h2>
        <button @click=${() => this._openFirmwareKey(device)}>Set up</button>
      </div>
      <p class="hint">
        ${device.update
          ? "Home Assistant needs the key of this device to send it new firmware from this page."
          : "Send new firmware to this device from here. That needs one last install over USB."}
        ${hasNoWayBack(device)
          ? html`<b>On an ESP8266, this is risky:</b> it can't go back to its old firmware, so an
              update that goes wrong needs the cable again.`
          : nothing}
        <a
          href="${DOCS}/updates#${hasNoWayBack(device) ? "esp8266" : "set-it-up-once"}"
          target="_blank"
          rel="noreferrer"
          >More about it</a
        >
      </p>
    </section>`;
  }

  // With a version, the device should get that one. Without, ESPHome builds the YAML as it is.
  async _build({ mac }, version) {
    this._upload = undefined;
    this._buildError = undefined;
    this._follows = mac;
    try {
      await this._call("build", { mac, version });
    } catch (err) {
      this._buildError = { mac, error: err.message };
    }
  }

  // While ESPHome builds, or after that went wrong. It is where the card for the installation
  // comes next.
  _renderBuild({ mac, build, update }) {
    const refused = this._buildError?.mac === mac && this._buildError.error;
    if (update?.in_progress || !(build || refused)) return nothing;
    const { file, percent, sending, running, error } = build ?? {};
    if (!running) {
      return html`<section class="card progress">
        <div class="heading"><h2>Nothing was installed</h2></div>
        <p class="error" role="alert">${refused || error}.</p>
      </section>`;
    }
    let text = "Looking for the device in ESPHome.";
    if (file) text = `ESPHome builds ${file}. The first time takes several minutes.`;
    if (percent !== null) text = `ESPHome builds ${file}: ${percent}%.`;
    if (sending) text = `Checking the firmware from ${file} and handing it to the bridge.`;
    return html`<section class="card progress">
      <div class="heading"><h2>Building new firmware</h2></div>
      <progress
        max="100"
        value=${percent === null || sending ? nothing : percent}
        aria-label="Progress"
      ></progress>
      <p class="hint" role="status">${text} You can close this page.</p>
    </section>`;
  }

  // To the editor of a file. For an app of Home Assistant, only the app itself has an address.
  _renderESPHomeLink(file, text, classes = "") {
    const page = this._data.esphome_page;
    const isApp = page.startsWith("/");
    const path = file.split("/").map(encodeURIComponent).join("/");
    return html`<a
      class=${classes}
      href=${isApp ? page : `${page}/device/${path}`}
      target=${isApp ? nothing : "_blank"}
      rel="noreferrer"
      @click=${(event) => isApp && this._link(event, page)}
      >${text}</a
    >`;
  }

  // Firmware from ESPHome or from a file
  _renderFirmware(device, bridge) {
    if (device.update.in_progress) return nothing;
    const upload = this._upload?.mac === device.mac ? this._upload : {};
    const busy = this._installsItself(device);
    const hasESPHome = this._data.has_esphome;
    // One install for both. Without changes, this button is for installing the same again.
    const version = device.changed_file ? this._newerVersion(device) : undefined;
    const choose = () => this.renderRoot.querySelector("#firmware").click();
    const send = (file) =>
      file && this._askFirst([device], () => this._sendFirmware(device, file));
    // Files over the card count for the card, whatever is under the pointer
    const over = (event) => {
      if (!event.dataTransfer.types.includes("Files")) return;
      event.preventDefault();
      this._dragging = Boolean(bridge?.online) && !busy;
      event.dataTransfer.dropEffect = this._dragging ? "copy" : "none";
    };
    const drop = (event) => {
      event.preventDefault();
      if (this._dragging) send(event.dataTransfer.files[0]);
      this._dragging = false;
    };
    return html`<section
      class="card firmware ${this._dragging ? "dragging" : ""}"
      @dragenter=${over}
      @dragover=${over}
      @dragleave=${(event) =>
        event.currentTarget.contains(event.relatedTarget) || (this._dragging = false)}
      @drop=${drop}
    >
      <div class="heading">
        <h2 class="grow">Install new firmware</h2>
        <button class="text" @click=${() => this._openFirmwareKey(device)}>Key</button>
        <button ?disabled=${!bridge?.online || busy} @click=${choose}>Choose file</button>
        ${hasESPHome
          ? html`<button
              class=${device.changed_file ? "primary" : ""}
              ?disabled=${!bridge?.online || busy}
              @click=${() => this._askFirst([device], () => this._build(device, version))}
            >
              Install from ESPHome
            </button>`
          : nothing}
      </div>
      <input
        id="firmware"
        type="file"
        accept=".bin"
        aria-label="Firmware file"
        hidden
        @change=${(event) => {
          send(event.target.files[0]);
          event.target.value = "";
        }}
      />
      ${upload.busy
        ? html`<progress aria-label="Progress"></progress>
            <p class="hint" role="status">Checking ${upload.file} and handing it to the bridge.</p>`
        : nothing}
      ${busy
        ? nothing
        : html`<p class="hint">
              ${hasESPHome && device.changed_file
                ? html`<b>Changed in ESPHome.</b> Your latest changes aren't on this device yet.`
                : hasESPHome && device.not_in_esphome
                  ? html`ESPHome has no device with the product
                      <b>${device.update.product}</b>. If you build this one in the Arduino IDE or
                      PlatformIO, do that again and drop
                      <a href="${DOCS}/updates#arduino" target="_blank" rel="noreferrer">the file</a>
                      here. If you renamed it in ESPHome, set <b>product</b> to its old name there.`
                : hasESPHome && this._data.esphome_problem
                  ? html`<b>Can't see what has changed in ESPHome.</b> ${this._data.esphome_problem}.`
                : hasESPHome
                  ? device.up_to_date && !this._newerVersion(device)
                    ? "Up to date with ESPHome."
                    : "ESPHome builds the YAML of this device, and the bridge sends the new firmware. You can also drop a file here."
                  : html`In ESPHome, select <b>Install</b> and <b>Download firmware binary</b>,
                      and take the <b>${hasNoWayBack(device) ? "Standard" : "OTA"} format</b>. Then
                      drop the file here. For one button that does all of this, tell Home Assistant
                      where your ESPHome is: open
                      <a href=${SETTINGS} @click=${(event) => this._link(event, SETTINGS)}
                        >the ESP-NOW integration</a
                      >
                      and select the gear.`}
              ${hasESPHome && this._data.esphome_page && device.esphome_file
                ? html`Its config is
                    ${this._renderESPHomeLink(device.esphome_file, device.esphome_file)}.`
                : nothing}
            </p>
            ${hasNoWayBack(device)
              ? html`<p class="hint">
                  <b>An ESP8266 can't go back to its old firmware.</b> If the new one doesn't work,
                  you need a USB cable.
                </p>`
              : nothing}`}
      ${upload.error
        ? html`<p class="error" role="alert"><b>${upload.file}:</b> ${upload.error}.</p>`
        : nothing}
    </section>`;
  }

  async _sendFirmware({ mac }, file) {
    const upload = { mac, file: file.name, busy: true };
    this._upload = upload;
    this._buildError = undefined;
    let error;
    try {
      const url = `/api/${DOMAIN}/firmware/${mac}`;
      const response = await this.hass.fetchWithAuth(url, { method: "POST", body: file });
      if (response.status === 413) error = "The file is too big for a device";
      else if (!response.ok) error = (await response.json()).message;
    } catch {
      error = "Home Assistant didn't answer. Try again";
    }
    if (error) {
      this._upload = { mac, file: file.name, error };
      return;
    }
    this._follows = mac;
    // The answer can be faster than the news that the installation has started
    setTimeout(() => {
      if (this._upload === upload) this._upload = undefined;
    }, 1000);
  }

  _renderEntity(entity) {
    // It has no state, because Home Assistant has a page for all tags
    if (entity.platform === "tag") {
      return html`<li>
        <button class="row entity" @click=${() => this._go("/config/tags")}>
          ${icon("nfc-variant")}
          <span class="grow">${entity.name}</span>
          <span class="value">Tags</span>
        </button>
      </li>`;
    }
    const state = this.hass.states[entity.entity_id];
    let text = "Disabled";
    if (state) {
      const isTime = /^\d{4}-\d\d-\d\dT/.test(state.state);
      const isKnown = !["unknown", "unavailable"].includes(state.state);
      if (state.entity_id.startsWith("button.")) text = "Button";
      else if (state.attributes.mode === "password" && isKnown) text = "••••••••";
      else if (isTime) text = ago(state.state, this._now);
      else if (state.entity_id.startsWith("event.") && state.state === "unknown") {
        const isPressed = ["button", "doorbell"].includes(state.attributes.device_class);
        text = isPressed ? "Not pressed yet" : "Nothing yet";
      }
      else text = this.hass.formatEntityState(state);
    }
    return html`<li>
      <button
        class="row entity"
        ?disabled=${!state}
        @click=${() => this._fire("hass-more-info", { entityId: entity.entity_id })}
      >
        ${state
          ? html`<ha-state-icon .hass=${this.hass} .stateObj=${state}></ha-state-icon>`
          : icon("eye-off-outline")}
        <span class="grow">${entity.name}</span>
        <span class="value">${text}</span>
      </button>
    </li>`;
  }

  // In Home Assistant's words, such as "open" for a door that is on
  _stateThen(device, { key, message }) {
    const id = key && device?.entities.find((e) => e.key === key)?.entity_id;
    const now = this.hass.states[id];
    if (!now) return message;
    const text = this.hass.formatEntityState(now, message);
    // People chose the words of the others
    return /^(select|text)\./.test(id) ? text : text.toLowerCase();
  }

  _when(time) {
    const { language, time_format: format } = this.hass.locale;
    const today = new Date(time).toDateString() === new Date(this._now).toDateString();
    return new Date(time).toLocaleString(language, {
      ...(today ? {} : { month: "short", day: "numeric" }),
      hour: "numeric",
      minute: "2-digit",
      ...({ 12: { hour12: true }, 24: { hour12: false } }[format] ?? {}),
    });
  }

  // What a device that is always on writes to its log, while its switch "Live log" is on
  _renderLog(device) {
    const log = device.live_log;
    const entity = device.entities.find((e) => e.key === "live_log" && e.platform === "switch");
    if (!log || !entity?.entity_id) return nothing;
    // Home Assistant drops a command for a switch that it can't reach
    const state = this.hass.states[entity.entity_id]?.state;
    const ready = state === "on" || state === "off";
    const turn = async (on) => {
      try {
        const action = on ? "turn_on" : "turn_off";
        await this.hass.callService("switch", action, { entity_id: entity.entity_id });
      } catch (error) {
        this._fire("hass-notification", { message: error.message });
      }
    };
    const clock = (time) =>
      new Date(time).toLocaleTimeString(this.hass.locale.language, { hour12: false });
    return html`<section class="card log">
      <div class="heading">
        <h2 class="grow">Log</h2>
        <button class=${log.on ? "" : "primary"} ?disabled=${!ready} @click=${() => turn(!log.on)}>
          ${log.on ? "Stop" : "Show the log"}
        </button>
      </div>
      ${log.lines.length
        ? html`<ol>
            ${log.lines.map(
              (line) => html`<li data-level=${line.level}><time>${clock(line.time)}</time> ${line.text}</li>`,
            )}
          </ol>`
        : nothing}
      <p class="hint">
        ${log.on
          ? "Every line that the device writes arrives here. It stops by itself after 10 minutes."
          : "Read what the device writes to its log, without a cable. Each line is cut after 120 characters."}
      </p>
    </section>`;
  }

  _renderActivity(activity, linked = false) {
    // A tab that is open during an update still has the old page, and gets entries that it doesn't know
    const newest = activity.filter((entry) => entry.type in ACTIVITY).reverse();
    if (!newest.length) return nothing;
    const problems = newest.filter(isProblem);
    const canFilter = problems.length > 0 && problems.length < newest.length;
    const found = canFilter && this._onlyProblems ? problems : newest;
    const shown = this._allActivity ? found : found.slice(0, ACTIVITY_ROWS);
    return html`<section class="card activity">
      <div class="heading">
        <h2 class="grow">Recent activity</h2>
        ${canFilter
          ? html`<div class="tabs">
              <button aria-pressed=${!this._onlyProblems} @click=${() => (this._onlyProblems = false)}>
                All
              </button>
              <button aria-pressed=${!!this._onlyProblems} @click=${() => (this._onlyProblems = true)}>
                Problems
              </button>
            </div>`
          : nothing}
      </div>
      <ol>
        ${shown.map((entry) => this._renderEntry(entry, linked))}
      </ol>
      ${found.length > ACTIVITY_ROWS && !this._allActivity
        ? html`<button class="text more" @click=${() => (this._allActivity = true)}>
            Show all ${found.length}
          </button>`
        : nothing}
    </section>`;
  }

  _renderEntry(entry, linked) {
    const [symbol, text, advice] = ACTIVITY[entry.type];
    const device = this._data.devices.find((d) => d.mac === entry.mac);
    const bridge = this._data.bridges.length > 1 && this._bridge(entry.bridge);
    const named = {
      ...entry,
      name: device ? this._name(device) : entry.name,
      bridge: bridge ? this._bridgeName(bridge) : "Bridge",
      state: this._stateThen(device, entry),
      detail: entry.type.startsWith("update") ? this._version(entry.detail) : entry.detail,
      since: entry.since && this._when(entry.since),
    };
    const more = advice?.(named);
    const content = html`<span class=${isProblem(entry) ? "tint warn" : "tint"}>${icon(symbol)}</span>
      <span class="grow">
        ${text(named)}${more ? html`<small>${more}</small>` : nothing}
      </span>
      <time datetime=${entry.time} title=${new Date(entry.time).toLocaleString()}>
        ${this._when(entry.time)}
      </time>`;
    return html`<li>
      ${linked && device
        ? this._renderDevicePath(device, content)
        : html`<div class="row">${content}</div>`}
    </li>`;
  }

  // Dialogs

  _close() {
    clearTimeout(this._answerTimer);
    this._stopPlace();
    this._dialog = undefined;
    this._closed += 1;
  }

  _renderDialog() {
    const dialog = this._dialog;
    if (!dialog) return nothing;
    const content = {
      pair: () => this._renderPairing(dialog),
      create: () => (dialog.file ? this._renderCreated(dialog) : this._renderCreate(dialog)),
      prepare: () => this._renderPrepare(dialog),
      rename: () => this._renderRename(dialog),
      battery: () => this._renderBatteryDialog(dialog),
      forget: () => this._renderForget(dialog),
      before: () => this._renderReplaceOld(dialog),
      place: () => this._renderPlace(dialog),
      "replace-device": () => this._renderReplaceDevice(dialog),
      build: () => this._renderBuildAll(dialog),
      risk: () => this._renderRiskDialog(dialog),
      "remove-bridge": () => this._renderRemoveBridge(dialog),
      "backup-key": () => this._renderBackupKey(dialog),
      led: () => this._renderLed(dialog),
      antenna: () => this._renderAntenna(dialog),
      cable: () => this._renderCable(dialog),
      wifi: () => this._renderWifi(dialog),
      channel: () => this._renderChannel(dialog),
      connection: () => this._renderConnection(dialog),
      "take-over": () => this._renderTakeOver(dialog),
      replace: () => this._renderReplace(dialog),
      connect: () => this._renderConnect(dialog),
      link: () => this._renderLinkDialog(dialog),
      "firmware-key": () => this._renderFirmwareKey(dialog),
    }[dialog.kind]();
    return html`<dialog
      aria-labelledby="dialog-title"
      @cancel=${(event) => {
        event.preventDefault();
        this._close();
      }}
      @click=${(event) => event.target === event.currentTarget && this._close()}
    >
      <div class="sheet">${content}</div>
    </dialog>`;
  }

  _renderDialogError(dialog) {
    return dialog.error ? html`<p class="error" role="alert">${dialog.error}</p>` : nothing;
  }

  // The action returns what changes in the dialog, or nothing to close it
  async _run(action) {
    const opened = this._closed;
    this._dialog = { ...this._dialog, busy: true, error: undefined };
    let next;
    try {
      next = await action();
    } catch (error) {
      next = { error: error.message };
    }
    // Someone may have closed it meanwhile, and opened another one
    if (this._closed === opened) this._dialog = next && { ...this._dialog, busy: false, ...next };
  }

  // A good place for a device. The bridge measures for as long as this is open.

  _openPlace(mac) {
    this._now = Date.now();
    this._dialog = { kind: "place", mac, opened: this._now, readings: [] };
    const opened = this._closed;
    this._placing = this.hass.connection.subscribeMessage(
      (place) => this._closed === opened && this._receivePlace(place),
      { type: `${DOMAIN}/find_place`, mac },
    );
    this._placing.catch((error) => {
      if (this._closed === opened) this._dialog = { ...this._dialog, error: error.message };
    });
  }

  _stopPlace() {
    this._placing?.then((stop) => stop()).catch(() => {});
    this._placing = undefined;
  }

  _receivePlace({ heard, asked, answers }) {
    this._now = Date.now();
    const next = { ...this._dialog, asked, answers, works: true };
    if (heard) {
      next.heardAt = this._now;
      next.readings = [...next.readings, heard].slice(-PLACE_READINGS);
    }
    this._dialog = next;
  }

  _renderPlace({ mac, opened, works, readings, heardAt, asked, answers, error }) {
    const device = this._data.devices.find((d) => d.mac === mac);
    if (!device) return this._renderGone();
    const name = this._name(device);
    let content;
    if (error) content = html`<p class="error" role="alert">${error}</p>`;
    else if (readings.length) {
      content = this._renderReadings(device, readings, asked && `${answers} of ${asked}`);
    } else if (!works && this._now - opened > PLACE_ANSWER_MS) {
      content = this._renderAlert("warn", "The bridge doesn't answer. It may need newer firmware.");
    } else {
      content = html`<p class="hint center">
        ${device.awake ? "Waiting for the first answer" : "Waiting until it wakes"}
      </p>`;
    }
    const silent = this._now - (heardAt ?? opened);
    return html`
      <h2 id="dialog-title">Find a good place</h2>
      <p>
        ${device.awake
          ? `Take ${name} to another place, and wait a few seconds there. The bridge asks it about once a second.`
          : `${name} sleeps, so it sends something only when it wakes. At each place, press its button or its reset button.`}
      </p>
      ${content}
      ${device.awake && works && silent > PLACE_SILENT_MS
        ? this._renderAlert("warn", "It doesn't answer now. It may be out of range here.")
        : nothing}
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Done</button>
      </div>
    `;
  }

  _renderReadings(device, readings, answered) {
    const last = { ...device, ...readings.at(-1) };
    const rssi = this._rssi(last);
    const via = this._via(last);
    const strength = rssi === null ? undefined : signal(rssi);
    return html`
      <div class="reading ${strength?.tone ?? ""}">
        <strong>${strength?.word ?? "Not measured"}</strong>
        <span>${rssi === null ? nothing : `${rssi} dBm`}</span>
      </div>
      <div class="readings" role="img" aria-label="The last readings, the newest one on the right">
        ${readings.map((reading) => {
          const value = this._rssi({ ...device, ...reading });
          if (value === null) return html`<i></i>`;
          // From -95 to -45 dBm
          const height = Math.min(100, Math.max(6, (value + 95) * 2));
          return html`<i class=${signal(value).tone} style="height: ${height}%"></i>`;
        })}
      </div>
      <dl class="facts few">
        <div><dt>Connected through</dt><dd>${this._viaText(last) ?? "Bridge"}</dd></div>
        ${answered ? html`<div><dt>Last answers</dt><dd>${answered}</dd></div>` : nothing}
      </dl>
      <p class="hint">
        ${via && rssi === null
          ? this._whyNoSignal(last, "this device")
          : html`Good or Excellent is what you want. Each bar is a reading, and a higher one is
            better${via ? html`. This is how well ${via} hears it` : nothing}.`}
      </p>
    `;
  }

  // Pairing

  _openPairing(name) {
    const online = this._data.bridges.filter((b) => b.online);
    const bridge = this._bridge(name) ?? online[0];
    if (!bridge) return;
    const phase = bridge.pairing.status === "open" ? "open" : "start";
    this._dialog = { kind: "pair", bridge: bridge.name, phase };
  }

  _startPairing(event) {
    event.preventDefault();
    const code = this.renderRoot.querySelector("#code")?.value ?? "";
    const { bridge } = this._dialog;
    this._run(async () => {
      await this._call("pair", { bridge, code });
      clearTimeout(this._answerTimer);
      this._answerTimer = setTimeout(() => {
        if (this._dialog?.phase !== "waiting") return;
        this._dialog = { ...this._dialog, phase: "start", error: "The bridge didn't answer. Try again." };
      }, ANSWER_MS);
      // The bridge can open pairing before this answer arrives
      const open = this._bridge(bridge)?.pairing.status === "open";
      return { phase: open ? "open" : "waiting" };
    });
  }

  _renderPairing(dialog) {
    const bridge = this._bridge(dialog.bridge);
    if (!bridge) return this._renderPairingProblem("The bridge is gone.");
    if (dialog.phase === "open") return this._renderPairingOpen(bridge);
    if (dialog.phase === "result") return this._renderPairingResult(bridge);
    const warning = dialog.sure ? undefined : this._renderPairingWarning(bridge);
    if (warning) return warning;
    const online = this._data.bridges.filter((b) => b.online);
    const waiting = dialog.busy || dialog.phase === "waiting";
    return html`<form @submit=${(event) => this._startPairing(event)}>
      <h2 id="dialog-title">Pair new device</h2>
      <ol class="steps">
        <li>Hold the device within about a meter of the bridge.</li>
        <li>Press <b>Start pairing</b>.</li>
        <li>
          Power the device. A new one looks for the bridge by itself. If it was paired before,
          start pairing on it, for example with its BOOT button.
        </li>
      </ol>
      ${online.length > 1
        ? html`<label class="field">
            <span>Bridge</span>
            <select
              ?disabled=${waiting}
              @change=${(e) => (this._dialog = { ...dialog, bridge: e.target.value, sure: false })}
            >
              ${online.map(
                (b) =>
                  html`<option value=${b.name} ?selected=${b.name === bridge.name}>
                    ${this._bridgeName(b)}
                  </option>`,
              )}
            </select>
          </label>`
        : nothing}
      <details>
        <summary>The device has a pairing code</summary>
        <label class="field">
          <span>Pairing code</span>
          <input id="code" type="password" maxlength="32" autocomplete="off" ?disabled=${waiting} />
        </label>
      </details>
      <p class="hint">
        Is it new and has nothing for this bridge on it yet?
        <button
          type="button"
          class="link"
          @click=${() => {
            const kind = this._data.has_esphome ? "create" : "prepare";
            this._dialog = { kind, bridge: bridge.name, name: "", chip: "esp32", example: "" };
          }}
        >
          ${this._data.has_esphome ? "Create it in ESPHome" : "Prepare it in ESPHome"}</button
        >
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${waiting || !bridge.online}>
          ${waiting ? "Starting" : "Start pairing"}
        </button>
      </div>
    </form>`;
  }

  // Makes the YAML of a new device in ESPHome, with all that it needs for the bridge
  _renderCreate(dialog) {
    const key = this._data.firmware_key;
    const change = (fields) => (this._dialog = { ...this._dialog, ...fields, error: undefined });
    const create = (event) => {
      event.preventDefault();
      const { name, chip } = dialog;
      const example = !NO_EXAMPLES.includes(chip) && dialog.example;
      const more = example ? { example } : {};
      this._run(async () => ({
        example,
        ...(await this._call("create_in_esphome", { name, chip, ...more })),
      }));
    };
    const makeKey = () =>
      this._run(async () => {
        await this._call("create_firmware_key");
        return {};
      });
    return html`<form @submit=${create}>
      <h2 id="dialog-title">Create a device in ESPHome</h2>
      <p>
        ESPHome gets a config that works with your bridge. You can change it there, and add your own
        parts.
      </p>
      <label class="field">
        <span>Name</span>
        <input
          id="new-name"
          required
          autofocus
          maxlength="64"
          autocomplete="off"
          placeholder="Garden sensor"
          ?disabled=${dialog.busy}
          .value=${dialog.name}
          @input=${(event) => change({ name: event.target.value })}
        />
      </label>
      <label class="field">
        <span>Chip</span>
        <select ?disabled=${dialog.busy} @change=${(event) => change({ chip: event.target.value })}>
          ${Object.entries(NEW_CHIPS).map(
            ([chip, name]) =>
              html`<option value=${chip} ?selected=${chip === dialog.chip}>${name}</option>`,
          )}
        </select>
      </label>
      ${NO_EXAMPLES.includes(dialog.chip)
        ? nothing
        : html`<label class="field">
            <span>What it is</span>
            <select
              ?disabled=${dialog.busy}
              @change=${(event) => change({ example: event.target.value })}
            >
              <option value="" ?selected=${!dialog.example}>Something else</option>
              ${Object.entries(EXAMPLES).map(
                ([power, examples]) =>
                  html`<optgroup label=${power}>
                    ${Object.entries(examples).map(
                      ([example, text]) =>
                        html`<option value=${example} ?selected=${example === dialog.example}>
                          ${text}
                        </option>`,
                    )}
                  </optgroup>`,
              )}
            </select>
          </label>`}
      ${dialog.chip === "esp8266"
        ? html`<p class="hint">
            An ESP8266 gets new versions over USB. They can also come over ESP-NOW, but first
            <a href="${DOCS}/updates#esp8266" target="_blank" rel="noreferrer">read about the risk</a>.
          </p>`
        : key
          ? nothing
          : html`<p>
              Do you want to update it without the cable later? Then make a key first. Everybody who
              controls this Home Assistant, or has one of its backups, can then install firmware on
              the device.
              <a href="${DOCS}/updates" target="_blank" rel="noreferrer">More about it</a>
              <button type="button" class="link" ?disabled=${dialog.busy} @click=${makeKey}>
                Make a key
              </button>
            </p>`}
      <p class="hint">
        Is it in ESPHome already?
        <button
          type="button"
          class="link"
          @click=${() => (this._dialog = { kind: "prepare", bridge: dialog.bridge })}
        >
          Get the lines for its YAML</button
        >
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._openPairing(dialog.bridge)}>
          Back
        </button>
        <button class="primary" ?disabled=${dialog.busy || !dialog.name.trim()}>
          ${dialog.busy ? "Creating" : "Create"}
        </button>
      </div>
    </form>`;
  }

  _renderCreated({ bridge, file, example }) {
    return html`
      <h2 id="dialog-title">${file} is in ESPHome</h2>
      <ol class="steps">
        ${example
          ? html`<li>Open it there. The first lines say what you need, and which pins to set.</li>`
          : html`<li>Open it there and add your own parts. It also works as it is.</li>`}
        <li>Connect the board over USB and select <b>Install</b>.</li>
        <li>Come back here and pair it.</li>
      </ol>
      <div class="buttons">
        <button class="text" @click=${() => this._openPairing(bridge)}>Pair it</button>
        ${this._renderESPHomeLink(file, "Open ESPHome", "button primary")}
      </div>
    `;
  }

  // The lines for the YAML of a new device. With the key in them, it needs the cable only once.
  _renderPrepare(dialog) {
    const key = this._data.firmware_key;
    const lines = [
      "external_components:",
      "  - source: github://shakogegia/espnow2mqtt@stable",
      "    refresh: 0s",
      "    components: [espnow2mqtt_device]",
      "",
      "espnow2mqtt_device:",
      ...(key ? ["  updates:", `    public_key: "${key}"`] : []),
    ];
    // A browser keeps what is behind the # for itself
    const converter = `${DOCS}/convert${key ? `#key=${encodeURIComponent(key)}` : ""}`;
    const create = () =>
      this._run(async () => {
        await this._call("create_firmware_key");
        return { copied: false };
      });
    return html`
      <h2 id="dialog-title">Prepare a device in ESPHome</h2>
      <ol class="steps">
        <li>
          Add these lines to its YAML, and remove <code>wifi</code>, <code>api</code> and
          <code>ota</code>. For a device that is on Wi-Fi so far,
          <a href=${converter} target="_blank" rel="noreferrer">the website does that for you</a>.
        </li>
        <li>Install it over USB.${key ? " Later updates need no cable." : nothing}</li>
        <li>Come back here and pair it.</li>
      </ol>
      <label class="field">
        <span>For the YAML</span>
        <textarea id="lines" rows=${lines.length} readonly wrap="off" .value=${lines.join("\n")}></textarea>
      </label>
      ${key
        ? html`<p class="hint">
            Is it an ESP8266? Then leave out <code>updates</code> and the key, or first
            <a href="${DOCS}/updates#esp8266" target="_blank" rel="noreferrer">read about the risk</a>.
          </p>`
        : html`<p>
            Do you want to update it without the cable later? Then make a key first, and the lines
            get it. Everybody who controls this Home Assistant, or has one of its backups, can then
            install firmware on the device.
            <a href="${DOCS}/updates" target="_blank" rel="noreferrer">More about it</a>
          </p>`}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._openPairing(dialog.bridge)}>Back</button>
        ${key
          ? nothing
          : html`<button class="text" ?disabled=${dialog.busy} @click=${create}>Make a key</button>`}
        <button
          class="primary"
          autofocus
          ?disabled=${dialog.busy}
          @click=${() => this._copyLines(lines.join("\n"))}
        >
          ${dialog.copied ? "Copied" : "Copy lines"}
        </button>
      </div>
    `;
  }

  _copyLines(lines) {
    return this._run(async () => {
      const text = this.renderRoot.querySelector("#lines");
      text.focus();
      text.select();
      // Browsers only allow it over HTTPS. Without it, the text is ready to be copied by hand
      await navigator.clipboard?.writeText(lines);
      return { copied: Boolean(navigator.clipboard) };
    });
  }

  // A bridge takes the devices of an earlier one only before its first pairing
  _renderPairingWarning(bridge) {
    if (bridge.backup_state === "unreadable") {
      return this._renderPairingChoice(
        "Do you have the backup key?",
        "This bridge found a backup of earlier devices that it can't open. With the key, they all come back, but only if you enter it before you pair a device.",
        "Enter the key",
        () => this._openBackupKey("enter"),
      );
    }
    const old = this._data.bridges.find(
      (b) => !b.online && this._deviceCount(b) && this._successors(b).includes(bridge),
    );
    if (!old) return undefined;
    return this._renderPairingChoice(
      `Does this bridge replace ${this._bridgeName(old)}?`,
      `That one is offline. ${this._bridgeName(bridge)} can take over its ${count(this._deviceCount(old), "device")}, but only before you pair a device with it.`,
      "Replace",
      () => (this._dialog = { kind: "take-over", old: old.name, bridge: bridge.name }),
    );
  }

  _renderPairingChoice(title, text, action, act) {
    return html`
      <h2 id="dialog-title">${title}</h2>
      <p>${text}</p>
      <div class="buttons">
        <button class="text" @click=${() => (this._dialog = { ...this._dialog, sure: true })}>
          Pair anyway
        </button>
        <button class="primary" @click=${act}>${action}</button>
      </div>
    `;
  }

  _renderPairingOpen(bridge) {
    const left = this._secondsLeft(bridge);
    const share = left === null ? 100 : (left / PERMIT_JOIN_SECONDS) * 100;
    return html`
      <h2 id="dialog-title">Looking for a device</h2>
      <div class="ring" style="--share: ${share}%">
        <span>${left === null ? icon("link-variant") : clock(left)}</span>
      </div>
      <p class="center">
        Power the device now, close to the bridge. If it was paired before, start pairing on it.
      </p>
      ${bridge.pairing.message === "NeedsCode"
        ? this._renderCodeNeeded()
        : bridge.pairing.message
          ? html`<p class="error" role="alert">${this._refusal(bridge, bridge.pairing.message)}</p>`
          : nothing}
      ${this._renderDialogError(this._dialog)}
      <div class="buttons">
        <button
          type="button"
          class="text"
          @click=${() =>
            this._run(async () => {
              await this._call("stop_pairing", { bridge: bridge.name });
              return undefined;
            })}
        >
          Stop
        </button>
        <button class="text" @click=${() => this._close()}>Keep looking in the background</button>
      </div>
    `;
  }

  _renderCodeNeeded() {
    return html`<form @submit=${(event) => this._startPairing(event)}>
      <p role="alert">This device has a pairing code. Enter it to go on.</p>
      <label class="field">
        <span>Pairing code</span>
        <input id="code" type="password" maxlength="32" autocomplete="off" required />
      </label>
      <div class="buttons">
        <button class="primary" ?disabled=${this._dialog.busy}>Use this code</button>
      </div>
    </form>`;
  }

  _refusal(bridge, reason) {
    return refusal(reason, Boolean(this._bridgeUpdate(bridge)));
  }

  _renderPairingResult(bridge) {
    const { status, device: mac, message } = bridge.pairing;
    if (status !== "paired") {
      return this._renderPairingProblem(
        {
          timeout: mac
            ? `The device ${macWithColons(mac)} didn't finish pairing. If it has a pairing code, enter the same one here. Then try again, and take the device's power off and on.`
            : "No device asked to pair within 2 minutes. Check that it has power and is close to the bridge. If it was paired before, it doesn't look for a bridge by itself, so start pairing on it, for example with its BOOT button.",
          refused: this._refusal(bridge, message),
        }[status] ?? "Pairing was stopped.",
      );
    }
    if (message) {
      return this._renderPairingProblem(
        `The device paired, but the bridge can't use its description: ${message}. Update the device's firmware, then pair it again.`,
        "Paired, but not ready",
      );
    }
    const device = this._data.devices.find((d) => d.mac === mac);
    if (!device) {
      return html`
        <div class="success">${icon("check-circle")}</div>
        <h2 id="dialog-title" class="center">Paired</h2>
        <p class="center">
          The device is telling the bridge what it can do. This takes a few seconds.
        </p>
        <div class="buttons">
          <button class="text" @click=${() => this._openPairing(bridge.name)}>Pair another</button>
          <button class="primary" @click=${() => this._close()}>Done</button>
        </div>
      `;
    }
    // Two devices with the same firmware have the same name, so this is the time to tell them apart
    const saveThen = (next) => {
      const changes = this._deviceChanges(device.device_id, this._name(device), device.name);
      const closed = this._closed;
      this._run(async () => {
        await this._saveDevice(device.device_id, changes);
        if (this._closed === closed) next();
        return this._dialog;
      });
    };
    const show = (event) => {
      event.preventDefault();
      saveThen(() => {
        this._close();
        this._go(`${HOME}/device/${mac}`);
      });
    };
    // Perhaps this is the new board of one that broke
    const silent = this._data.devices.filter(
      (d) => d.mac !== mac && d.name === device.name && this._isQuiet(d),
    );
    const broken = silent.length === 1 && !device.before && silent[0];
    return html`<form @submit=${show}>
      <div class="success">${icon("check-circle")}</div>
      <h2 id="dialog-title" class="center">${this._name(device)} is paired</h2>
      <p class="center">Its values are now in Home Assistant.</p>
      ${device.device_id
        ? html`<label class="field">
              <span>Name</span>
              <input id="name" .defaultValue=${this._name(device)} placeholder=${device.name} />
            </label>
            ${this._renderArea(device.device_id)}`
        : nothing}
      ${device.before
        ? html`<p class="hint">
            It was on Wi-Fi with ESPHome before. Its page lets it keep its entity IDs and history.
          </p>`
        : nothing}
      ${broken
        ? html`<p class="hint">
            You have another ${device.name}, and nothing comes from it any more. If this is its new
            board, it can
            <button
              type="button"
              class="link"
              @click=${() => this._openReplaceDevice(broken.mac, device.mac)}
            >
              take its place</button
            >.
          </p>`
        : nothing}
      ${this._renderDialogError(this._dialog)}
      <div class="buttons">
        <button
          type="button"
          class="text"
          ?disabled=${this._dialog.busy}
          @click=${() => saveThen(() => this._openPairing(bridge.name))}
        >
          Pair another
        </button>
        <button class="primary" ?disabled=${this._dialog.busy}>Show device</button>
      </div>
    </form>`;
  }

  _renderPairingProblem(text, title = "No device paired") {
    return html`
      <h2 id="dialog-title">${title}</h2>
      <p>${text}</p>
      <p>
        <a href="${DOCS}/pairing#a-device-doesn-t-pair" target="_blank" rel="noreferrer">More help</a>
      </p>
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Close</button>
        <button class="primary" @click=${() => this._openPairing(this._dialog.bridge)}>
          Try again
        </button>
      </div>
    `;
  }

  // The other dialogs

  _dialogDevice(dialog) {
    return this._data.devices.find((d) => d.mac === dialog.mac);
  }

  _openRename(id, name, ownName, bridge) {
    this._dialog = { kind: "rename", id, name, ownName, bridge };
  }

  // What the user changed in the fields for the name and the area.
  // Without a name, or with its own one, the device keeps the name from its firmware.
  _deviceChanges(id, shownName, ownName) {
    const name = this.renderRoot.querySelector("#name")?.value.trim();
    const area = this.renderRoot.querySelector("#area")?.value;
    return {
      ...(name !== undefined &&
        name !== shownName && { name_by_user: name && name !== ownName ? name : null }),
      ...(area !== undefined && area !== this._areaId(id) && { area_id: area || null }),
    };
  }

  async _saveDevice(id, changes) {
    if (!Object.keys(changes).length) return;
    await this.hass.callWS({ type: "config/device_registry/update", device_id: id, ...changes });
  }

  _areaId(id) {
    return this.hass.devices[id]?.area_id ?? "";
  }

  _renderArea(id) {
    const areas = Object.values(this.hass.areas).sort((a, b) => a.name.localeCompare(b.name));
    if (!areas.length) return nothing;
    const chosen = this._areaId(id);
    return html`<label class="field">
      <span>Area</span>
      <select id="area">
        <option value="" .selected=${!chosen}>No area</option>
        ${areas.map(
          (area) =>
            html`<option value=${area.area_id} .selected=${area.area_id === chosen}>
              ${area.name}
            </option>`,
        )}
      </select>
    </label>`;
  }

  _renderRename(dialog) {
    const save = (event) => {
      event.preventDefault();
      const changes = this._deviceChanges(dialog.id, dialog.name, dialog.ownName);
      this._run(async () => {
        await this._saveDevice(dialog.id, changes);
        return undefined;
      });
    };
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Edit ${dialog.name}</h2>
      <label class="field">
        <span>Name</span>
        <input id="name" .defaultValue=${dialog.name} placeholder=${dialog.ownName} autofocus />
      </label>
      <p class="hint">Leave it empty to use its own name, ${dialog.ownName}.</p>
      ${this._renderArea(dialog.id)}
      ${this._renderLedSetting(this._bridge(dialog.bridge))}
      ${this._renderAntennaSetting(this._bridge(dialog.bridge))}
      ${this._renderChannelSetting(this._bridge(dialog.bridge))}
      ${this._renderCableSetting(this._bridge(dialog.bridge))}
      ${this._renderWifiSetting(this._bridge(dialog.bridge))}
      ${dialog.bridge && this._data.has_backup_key ? this._renderBackupSetting() : nothing}
      ${this._renderReplaceSetting(this._bridge(dialog.bridge))}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy}>Save</button>
      </div>
    </form>`;
  }

  _renderReplaceOld(dialog) {
    const before = dialog.done ?? this._dialogDevice(dialog)?.before;
    if (!before) return this._renderGone();
    if (dialog.done) return this._renderReplaced(before);
    const { name, users } = before;
    return html`
      <h2 id="dialog-title">Replace the old ${name}?</h2>
      ${this._renderTakenOver(before)}
      <p>The old device leaves Home Assistant's ESPHome integration. You can't undo this.</p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="primary"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              await this._call("keep_entities", { mac: dialog.mac });
              return users.length ? { done: before } : undefined;
            })}
        >
          ${dialog.busy ? "Replacing" : "Replace"}
        </button>
      </div>
    `;
  }

  // What the user has to do after a device was replaced
  _renderReplaced({ users }) {
    return html`
      <h2 id="dialog-title">The old device is replaced</h2>
      <p>These use the device itself and not its entities. Open them and choose the device again:</p>
      <ul class="names">
        ${users.map((user) => html`<li>${user}</li>`)}
      </ul>
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Done</button>
      </div>
    `;
  }

  // What one device gets from another
  _renderTakenOver({ kept, gone, users }) {
    return html`
      ${kept.length
        ? html`<p>
            ${kept.length === 1
              ? "One entity takes over the old ID, with its history and settings:"
              : `${kept.length} entities take over the old IDs, with their history and settings:`}
          </p>
          <ul class="names">
            ${kept.map((id) => html`<li>${id}</li>`)}
          </ul>`
        : html`<p>None of its entities has the same name as before, so they all stay as they are.</p>`}
      <p>The device also gets the old name, area and labels.</p>
      ${gone.length
        ? html`<p>Nothing takes the place of these, so they go away: ${gone.join(", ")}.</p>`
        : nothing}
      ${users.length
        ? html`<p>
            These use the device itself and not its entities. Choose the device in them again
            afterwards: ${users.join(", ")}.
          </p>`
        : nothing}
    `;
  }

  // One with the same firmware is the first choice
  _openReplaceDevice(mac, by) {
    const old = this._data.devices.find((d) => d.mac === mac);
    const twins = this._data.devices.filter((d) => d.mac !== mac && d.name === old.name);
    this._dialog = { kind: "replace-device", old };
    this._chooseReplacement(by ?? (twins.length === 1 ? twins[0].mac : ""));
  }

  async _chooseReplacement(by) {
    const opened = this._closed;
    const { old } = this._dialog;
    this._dialog = { kind: "replace-device", old, by };
    if (!by) return;
    let next;
    try {
      next = { before: await this._call("replacement", { mac: old.mac, by }) };
    } catch (error) {
      next = { error: error.message };
    }
    if (this._closed !== opened || this._dialog?.by !== by) return;
    this._dialog = { ...this._dialog, ...next };
  }

  _renderReplaceDevice(dialog) {
    const { old, by, before } = dialog;
    if (dialog.done) return this._renderReplaced(before);
    const { devices } = this._data;
    // It goes away while this is busy
    if (!dialog.busy && !devices.some((d) => d.mac === old.mac)) return this._renderGone();
    const others = devices
      .filter((d) => d.mac !== old.mac)
      .sort((a, b) => this._name(a).localeCompare(this._name(b)));
    // Two boards with the same firmware have the same name
    const label = (d) =>
      others.some((other) => other !== d && this._name(other) === this._name(d)) ||
      this._name(d) === this._name(old)
        ? `${this._name(d)} (${macWithColons(d.mac)})`
        : this._name(d);
    return html`
      <h2 id="dialog-title">Replace ${this._name(old)}</h2>
      <p>
        If its board broke, another one can take its place. Install the same firmware on it and pair
        it, and then choose it here.
      </p>
      ${others.length
        ? html`<label class="field">
            <span>New device</span>
            <select
              id="replacement"
              ?disabled=${dialog.busy}
              @change=${(event) => this._chooseReplacement(event.target.value)}
            >
              <option value="" ?selected=${!by}>Choose</option>
              ${others.map(
                (d) => html`<option value=${d.mac} ?selected=${d.mac === by}>${label(d)}</option>`,
              )}
            </select>
          </label>`
        : nothing}
      ${before
        ? html`${this._renderTakenOver(before)}
            <p>
              The bridge forgets the old one, ${macWithColons(old.mac)}. You can't undo this.
            </p>`
        : nothing}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="primary"
          ?disabled=${dialog.busy || !before}
          @click=${() =>
            this._run(async () => {
              await this._call("replace_device", { mac: old.mac, by });
              this._go(`${HOME}/device/${by}`);
              return before.users.length ? { done: true } : undefined;
            })}
        >
          ${dialog.busy ? "Replacing" : "Replace"}
        </button>
      </div>
    `;
  }

  _renderForget(dialog) {
    const device = this._dialogDevice(dialog);
    if (!device) return this._renderGone();
    const name = this._name(device);
    const closed = this._closed;
    const leave = () => {
      if (this._closed !== closed) return;
      this._close();
      this._go(HOME);
    };
    const online = this._bridge(device.bridge)?.online;
    if (dialog.phase === "unconfirmed" || !online) {
      return html`
        <h2 id="dialog-title">Remove ${name} from Home Assistant?</h2>
        <p>
          ${online
            ? "The bridge didn't confirm that it forgot the device. It may not know the device any more."
            : "The bridge is offline, so it can't forget the device now."}
          You can remove the device from Home Assistant only. If the bridge still knows it, the
          device comes back when the bridge reconnects.
        </p>
        ${this._renderDialogError(dialog)}
        <div class="buttons">
          <button class="text" @click=${() => this._close()}>Cancel</button>
          <button
            class="danger"
            ?disabled=${dialog.busy}
            @click=${() =>
              this._run(async () => {
                await this._call("remove_device", { mac: device.mac });
                leave();
              })}
          >
            Remove
          </button>
        </div>
      `;
    }
    return html`
      <h2 id="dialog-title">Forget ${name}?</h2>
      <p>
        The bridge deletes the device's key, and its entities leave Home Assistant. To use the
        device again, you have to pair it again.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="danger"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              const { confirmed } = await this._call("forget", { mac: device.mac });
              if (!confirmed) return { phase: "unconfirmed" };
              leave();
              return undefined;
            })}
        >
          ${dialog.busy ? "Forgetting" : "Forget"}
        </button>
      </div>
    `;
  }

  _renderRemoveBridge(dialog) {
    const bridge = this._bridge(dialog.bridge);
    if (!bridge) return this._renderGone();
    return html`
      <h2 id="dialog-title">Remove ${this._bridgeName(bridge)}?</h2>
      <p>
        Do this if you no longer use this bridge. If it connects again, it comes back by itself.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="danger"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              await this._call("remove_bridge", { name: bridge.name });
              return undefined;
            })}
        >
          Remove
        </button>
      </div>
    `;
  }

  _renderReturned(restore) {
    const [title, text] = this._return(restore);
    return html`
      <h2 id="dialog-title">${title}</h2>
      <p role="status">${text} ${restore.done_at ? nothing : "You don't have to pair them."}</p>
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Done</button>
      </div>
    `;
  }

  // It follows what happens, so it can stay open until the devices are back
  _renderReplace(dialog) {
    const bridge = this._bridge(dialog.bridge);
    if (!bridge) return this._renderGone();
    // One that still works is on until the user unplugs it
    const waits = dialog.works && bridge.online && bridge.mac === dialog.mac;
    if (bridge.online && !waits && this._showsReturn(bridge)) return this._renderReturned(bridge.restore);
    const close = html`<div class="buttons">
      <button class="primary" @click=${() => this._close()}>Done</button>
    </div>`;
    if (bridge.online && !waits && bridge.mac === dialog.mac) {
      return html`<h2 id="dialog-title">The bridge is back</h2>
        <p>It is online again, so you don't have to replace it.</p>
        ${close}`;
    }
    if (bridge.online && !waits) {
      return html`<h2 id="dialog-title">The new bridge is connected</h2>
        <p role="status">
          ${this._hasBackup(bridge) || bridge.backup_state === "none"
            ? "It takes the devices from the backup, which takes about a minute."
            : "It looks for the backup of your devices. Its card says if something is missing."}
        </p>
        ${close}`;
    }
    const usb = this._usb(bridge) || bridge.port;
    const found = this._newBridges();
    const path = usb ? SETTINGS : "/config/integrations/dashboard";
    const others = this._data.bridges.some((b) => b.online && b.can_take_over);
    return html`
      <h2 id="dialog-title">Replace ${this._bridgeName(bridge)}</h2>
      <ol class="steps">
        <li>
          Unplug the old bridge, and don't use it as a bridge again.
          ${dialog.works
            ? html`<span role="status">
                ${bridge.online ? "It is still on. This window shows when it is off." : "It is off now."}
              </span>`
            : nothing}
        </li>
        <li>
          <a href="${DOCS}/flash" target="_blank" rel="noreferrer">Install the bridge</a> on another
          ESP32. If you made the old one with your own YAML, use the same file.
        </li>
        <li>
          ${usb
            ? "Plug it into the computer with Home Assistant, and select its port. If the port has the same name as before, there is nothing to select."
            : found.length
              ? html`Home Assistant has found <strong>${found.map(({ name }) => name).join(", ")}</strong>.`
              : "Add it when Home Assistant finds it. This window shows when it does."}
          ${usb || found.length
            ? html`<a href=${path} @click=${(event) => this._link(event, path)}>
                ${usb ? "Select the port" : "Add"}
              </a>`
            : nothing}
        </li>
        <li>
          ${this._hasBackup(bridge)
            ? "Wait about a minute. Its devices come back by themselves, and you don't have to pair them."
            : "Pair the devices again, because this bridge has no backup. They keep their names."}
        </li>
      </ol>
      ${others && this._hasBackup(bridge)
        ? html`<p class="hint">
            Did you already pair a device with the new bridge? Remove that device here first. The new
            bridge can then get the others, and you pair the removed one again.
          </p>`
        : nothing}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Close</button>
      </div>
    `;
  }

  _renderTakeOver(dialog) {
    if (dialog.phase === "started") {
      const bridge = this._bridge(dialog.old);
      if (bridge?.online && this._showsReturn(bridge)) return this._renderReturned(bridge.restore);
      return html`
        <h2 id="dialog-title">The new bridge restarts</h2>
        <p>
          It takes the devices from the backup, which takes about a minute. The devices find it by
          themselves, a sleeping one when it next wakes. You don't have to pair them.
        </p>
        <div class="buttons">
          <button class="primary" @click=${() => this._close()}>Done</button>
        </div>
      `;
    }
    const old = this._bridge(dialog.old);
    const found = old && !old.online ? this._successors(old) : [];
    const successor = found.find((b) => b.name === dialog.bridge) ?? found[0];
    if (!successor) return this._renderGone();
    return html`
      <h2 id="dialog-title">Replace ${this._bridgeName(old)}?</h2>
      ${found.length > 1
        ? html`<label class="field">
            <span>New bridge</span>
            <select
              ?disabled=${dialog.busy}
              @change=${(e) => (this._dialog = { ...dialog, bridge: e.target.value })}
            >
              ${found.map(
                (b) =>
                  html`<option value=${b.name} ?selected=${b === successor}>
                    ${this._bridgeName(b)}
                  </option>`,
              )}
            </select>
          </label>`
        : nothing}
      <p>
        ${this._bridgeName(successor)} gets its devices. The old bridge must stay off. If you turn it
        on again later, it starts without devices.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="primary"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              await this._call("take_over", { bridge: successor.name, old: old.name });
              return { phase: "started" };
            })}
        >
          Replace
        </button>
      </div>
    `;
  }

  _openLed({ name, led }) {
    this._dialog = { ...led, kind: "led", bridge: name };
  }

  _renderLedSetting(bridge) {
    if (!bridge?.online || !bridge.led?.can_set) return nothing;
    const { pin, color } = bridge.led;
    return html`<p class="setting">
      <span>
        Built-in LED
        <span class="secondary">${pin === null ? "Not set up" : `Pin ${pin}${color ? ", color LED" : ""}`}</span>
      </span>
      <button type="button" class="text" @click=${() => this._openLed(bridge)}>
        ${pin === null ? "Set up" : "Change"}
      </button>
    </p>`;
  }

  // What the user chose, from the pins that the bridge has
  _antennaChoice({ low, high }) {
    const board = ANTENNA_BOARDS.findIndex(
      (b) => String([...b.low, b.pin]) === String([...low, ...high]),
    );
    const isSet = low.length + high.length > 0;
    if (board >= 0) return { board, external: high.length > 0, isSet };
    // The first board is only a suggestion. A pin is there if the bridge has one of an unknown board
    const pin = [...high, ...low][0];
    const isHigh = high.length > 0 || !low.length;
    return { board: isSet ? -1 : 0, external: true, pin, isHigh, isSet };
  }

  _openAntenna({ name, antenna }) {
    this._dialog = { ...this._antennaChoice(antenna), kind: "antenna", bridge: name };
  }

  _renderAntennaSetting(bridge) {
    if (!bridge?.online || !bridge.antenna?.can_set) return nothing;
    const { board, external, pin, isHigh, isSet } = this._antennaChoice(bridge.antenna);
    let text = "Only for boards with a built-in antenna and a socket";
    if (isSet && board >= 0) text = external ? "External, in the socket" : "Built-in";
    else if (isSet) text = `Pin ${pin} is ${isHigh ? "high" : "low"}`;
    return html`<p class="setting">
      <span>
        Antenna
        <span class="secondary">${text}</span>
      </span>
      <button type="button" class="text" @click=${() => this._openAntenna(bridge)}>
        ${isSet ? "Change" : "Set up"}
      </button>
    </p>`;
  }

  _renderAntenna(dialog) {
    const change = (fields) => (this._dialog = { ...this._dialog, ...fields, error: undefined });
    const set = (low, high) =>
      this._run(async () => {
        await this._call("set_antenna", { bridge: dialog.bridge, low, high });
        return undefined;
      });
    const board = ANTENNA_BOARDS[dialog.board];
    const save = (event) => {
      event.preventDefault();
      const pin = board?.pin ?? this.renderRoot.querySelector("#pin").valueAsNumber;
      const low = board?.low ?? [];
      if (board ? dialog.external : dialog.isHigh) set(low, [pin]);
      else set([...low, pin], []);
    };
    const choice = (label, isChosen, onchange) => html`<label class="check">
      <input
        type="radio"
        name="choice"
        .checked=${isChosen}
        ?disabled=${dialog.busy}
        @change=${onchange}
      />
      <span>${label}</span>
    </label>`;
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Antenna of the bridge</h2>
      <p>
        Some boards have a small antenna built in and a socket for a bigger one, and use the socket
        only if the bridge tells them. Connect the antenna before you choose it here, while the
        board has no power.
        <a href="${DOCS}/boards#antenna-pin" target="_blank" rel="noreferrer">More about this</a>
      </p>
      <label class="field">
        <span>Board</span>
        <select
          id="board"
          ?disabled=${dialog.busy}
          @change=${(event) => change({ board: Number(event.target.value) })}
        >
          ${ANTENNA_BOARDS.map(
            ({ name }, i) =>
              html`<option value=${i} ?selected=${i === dialog.board}>${name}</option>`,
          )}
          <option value="-1" ?selected=${!board}>Another board</option>
        </select>
      </label>
      ${board
        ? html`${choice("External antenna, in the socket", dialog.external, () => change({ external: true }))}
          ${choice("Built-in antenna", !dialog.external, () => change({ external: false }))}`
        : html`<label class="field">
              <span>Pin that chooses the antenna (GPIO number)</span>
              <input
                id="pin"
                type="number"
                min="0"
                max="99"
                required
                autocomplete="off"
                .defaultValue=${String(dialog.pin ?? "")}
                ?disabled=${dialog.busy}
              />
            </label>
            ${choice("High for the antenna that you want", dialog.isHigh, () => change({ isHigh: true }))}
            ${choice("Low for the antenna that you want", !dialog.isHigh, () => change({ isHigh: false }))}`}
      <p class="hint">
        The bridge tries the antenna for a few seconds. If Home Assistant can't reach the bridge
        with it, the bridge goes back.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        ${dialog.isSet
          ? html`<button
              type="button"
              class="text"
              ?disabled=${dialog.busy}
              @click=${() => set([], [])}
            >
              Remove
            </button>`
          : nothing}
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy}>
          ${dialog.busy ? "Trying" : "Try and save"}
        </button>
      </div>
    </form>`;
  }

  _renderChannelSetting(bridge) {
    if (!bridge?.online || !bridge.can_set_channel) return nothing;
    const { channel } = bridge.health;
    return html`<p class="setting">
      <span>
        Wi-Fi channel
        <span class="secondary">${channel}</span>
      </span>
      <button
        type="button"
        class="text"
        @click=${() => this._openChannel(bridge.name, channel)}
      >
        Change
      </button>
    </p>`;
  }

  _renderCableSetting(bridge) {
    if (!bridge?.online || !bridge.can_use_cable) return nothing;
    return html`<p class="setting">
      <span>
        USB cable
        <span class="secondary">
          Works without Wi-Fi, if the bridge is plugged into the computer with Home Assistant
        </span>
      </span>
      <button
        type="button"
        class="text"
        @click=${() => (this._dialog = { kind: "cable", bridge: bridge.name })}
      >
        Use it
      </button>
    </p>`;
  }

  _renderWifiSetting(bridge) {
    if (!bridge?.online || !this._usb(bridge)?.can_use_wifi) return nothing;
    return html`<p class="setting">
      <span>
        Wi-Fi
        <span class="secondary">Works anywhere in your home, without the cable to Home Assistant</span>
      </span>
      <button
        type="button"
        class="text"
        @click=${() => (this._dialog = { kind: "wifi", bridge: bridge.name })}
      >
        Use it
      </button>
    </p>`;
  }

  // The same steps as in Home Assistant's settings. The password goes no other way, because
  // Home Assistant can write what this page sends otherwise into its log.
  async _useWifi(usb, ssid, password) {
    const send = async (method, path, data) => {
      try {
        return await this.hass.callApi(method, USB_STEPS + path, data);
      } catch (error) {
        throw new Error(error.body?.message ?? "Home Assistant doesn't answer. Look at the bridge again later.");
      }
    };
    const { flow_id: flow } = await send("POST", "", {
      handler: [usb.entry_id, "usb_bridge"],
      subentry_id: usb.id,
    });
    await send("POST", `/${flow}`, { next_step_id: "wifi" });
    let step = await send("POST", `/${flow}`, { ssid, password });
    while (step.type.startsWith("progress")) {
      await new Promise((resolve) => setTimeout(resolve, 1000));
      step = await send("GET", `/${flow}`);
    }
    if (step.type === "abort") return { phase: "done" };
    await send("DELETE", `/${flow}`);
    const localize = await this.hass.loadBackendTranslation("config_subentries", "espnow2mqtt");
    const key = `component.espnow2mqtt.config_subentries.usb_bridge.error.${step.errors.base}`;
    return { error: localize(key, step.description_placeholders) || "Something went wrong." };
  }

  _renderWifi(dialog) {
    const bridge = this._bridge(dialog.bridge);
    if (dialog.phase === "done") {
      return html`
        <h2 id="dialog-title">${this._bridgeName(bridge)} uses Wi-Fi</h2>
        <p>You can unplug it from the computer now and put it anywhere in your home.</p>
        <p class="hint">
          It uses the channel of your router now. Your devices search for it, which can take a few
          minutes. A device that sleeps comes back when it wakes up.
        </p>
        <div class="buttons">
          <button class="primary" @click=${() => this._close()}>Done</button>
        </div>
      `;
    }
    const start = (event) => {
      event.preventDefault();
      const [ssid, password] = ["#ssid", "#password"].map((id) => this.renderRoot.querySelector(id).value);
      this._run(() => this._useWifi(this._usb(bridge), ssid, password));
    };
    return html`<form @submit=${start}>
      <h2 id="dialog-title">Use Wi-Fi instead of the USB cable</h2>
      <label class="field">
        <span>Name of the Wi-Fi</span>
        <input id="ssid" required maxlength="32" autocomplete="off" ?disabled=${dialog.busy} autofocus />
      </label>
      <label class="field">
        <span>Password</span>
        <input id="password" type="password" maxlength="64" autocomplete="off" ?disabled=${dialog.busy} />
      </label>
      <p class="hint">
        It needs 2.4 GHz. Only the bridge keeps the password. Its devices, its name and its backup stay.
      </p>
      ${dialog.busy
        ? html`<progress aria-label="Progress"></progress>
            <p class="hint" role="status">
              The bridge gets its other firmware and connects to your Wi-Fi, which takes a few minutes.
              Leave it plugged in. You can close this.
            </p>`
        : nothing}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>
          ${dialog.busy ? "Close" : "Cancel"}
        </button>
        <button class="primary" ?disabled=${dialog.busy}>Use Wi-Fi</button>
      </div>
    </form>`;
  }

  _renderCable(dialog) {
    return html`
      <h2 id="dialog-title">Use a USB cable instead of Wi-Fi</h2>
      <ol class="steps">
        <li>Plug ${this._bridgeName(this._bridge(dialog.bridge))} into the computer with Home Assistant.</li>
        <li>
          Open the settings of ESP-NOW, select <strong>Add a USB bridge</strong>, and select its port.
        </li>
        <li>Home Assistant finds the bridge there and asks if it should switch. That takes a minute or two.</li>
      </ol>
      <p class="hint">Its devices, its name and its backup stay.</p>
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Close</button>
        <button class="primary" @click=${() => this._go(SETTINGS)}>Open the settings</button>
      </div>
    `;
  }

  _openReplaceBridge({ name, mac, online }) {
    this._dialog = { kind: "replace", bridge: name, mac, works: online };
  }

  // The card has a button for it only while the bridge is offline
  _renderReplaceSetting(bridge) {
    if (!bridge || !this._deviceCount(bridge)) return nothing;
    return html`<p class="setting">
      <span>
        Another board
        <span class="secondary">A new bridge takes over the devices, such as on a better board</span>
      </span>
      <button type="button" class="text" @click=${() => this._openReplaceBridge(bridge)}>Replace</button>
    </p>`;
  }

  // Also for a bridge that is offline, because a broken one is a reason to want the key
  _renderBackupSetting() {
    return html`<p class="setting">
      <span>
        Backup key
        <span class="secondary">Only needed if you lose Home Assistant and its backups</span>
      </span>
      <button type="button" class="text" @click=${() => this._openBackupKey("show")}>Show</button>
    </p>`;
  }

  _openBackupKey(phase) {
    this._dialog = { kind: "backup-key", phase };
  }

  _renderConnection(dialog) {
    const device = this._dialogDevice(dialog);
    if (!device) return this._renderGone();
    const bridge = this._bridge(device.bridge);
    const canSet = Boolean(bridge?.health.connections);
    const save = (event) => {
      event.preventDefault();
      const connection = this.renderRoot.querySelector("#connection").value || null;
      this._run(async () => {
        await this._call("set_connection", { mac: device.mac, connection });
        return undefined;
      });
    };
    const ways = [
      ["", "Automatic"],
      [DIRECT, "Straight to the bridge"],
      ...this._relaysFor(device).map((relay) => [relay.mac, `Through ${this._name(relay)}`]),
    ];
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Connection of ${this._name(device)}</h2>
      <p>
        With <strong>Automatic</strong>, the device finds the best way by itself. That is right for
        almost every device.
      </p>
      <label class="field">
        <span>Connection</span>
        <select id="connection" ?disabled=${dialog.busy || !canSet} autofocus>
          ${ways.map(
            ([way, text]) => html`<option value=${way} .selected=${way === (device.connection ?? "")}>
              ${text}
            </option>`,
          )}
        </select>
      </label>
      <p class="hint">
        ${canSet
          ? `If the way that you choose doesn't work, the device uses another one until it does. ${
              device.awake ? "The change" : "The device sleeps, so the change"
            } shows after its next reports. An update always takes the best way.`
          : `To choose, ${bridge ? this._bridgeName(bridge) : "the bridge"} needs a newer version. Install its update first.`}
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy || !canSet}>Save</button>
      </div>
    </form>`;
  }

  async _openChannel(bridge, channel) {
    const opened = this._closed;
    this._dialog = { kind: "channel", bridge, channel, listens: true };
    let next;
    try {
      next = { suggestion: await this._call("suggest_channel", { bridge }) };
    } catch (error) {
      next = { noSuggestion: error.message };
    }
    if (this._closed !== opened || this._dialog?.kind !== "channel") return;
    // Not over a choice that somebody has made meanwhile
    const best = !this._dialog.chosen && next.suggestion?.channel;
    this._dialog = { ...this._dialog, ...next, listens: false, ...(best && { channel: best }) };
  }

  _channelAdvice({ listens, suggestion, noSuggestion }) {
    if (listens) return "The bridge listens which channels are busy. That takes a few seconds.";
    if (noSuggestion) return `No suggestion now. ${noSuggestion}`;
    return CHANNEL_REASONS[suggestion?.reason]?.(suggestion.channel, suggestion.current);
  }

  _renderChannel(dialog) {
    const networks = dialog.suggestion?.networks ?? {};
    const advice = this._channelAdvice(dialog);
    const save = (event) => {
      event.preventDefault();
      const channel = Number(this.renderRoot.querySelector("#channel").value);
      this._run(async () => {
        await this._call("set_channel", { bridge: dialog.bridge, channel });
        return undefined;
      });
    };
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Wi-Fi channel of the bridge</h2>
      <p>
        The bridge uses no Wi-Fi network, but its devices share the air with the networks around
        them. The channels 1, 6 and 11 don't overlap.
      </p>
      <p>
        The devices look for the bridge on the new channel by themselves. One that sleeps needs
        until it has something to report.
      </p>
      <label class="field">
        <span>Channel</span>
        <select
          id="channel"
          ?disabled=${dialog.busy}
          @change=${(event) =>
            (this._dialog = { ...this._dialog, chosen: true, channel: Number(event.target.value) })}
        >
          ${CHANNELS.map(
            (number) => html`<option value=${number} .selected=${number === dialog.channel}>
              ${number}${number in networks ? ` (${count(networks[number], "network")} nearby)` : ""}
            </option>`,
          )}
        </select>
      </label>
      ${advice ? html`<p class="hint" role="status">${advice}</p>` : nothing}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy}>Save</button>
      </div>
    </form>`;
  }

  _renderLed(dialog) {
    const { bridge } = dialog;
    // The LED blinks, and then the switch is off
    const set = (pin, inverted, color) =>
      this._run(async () => {
        await this._call("set_led", { bridge, pin, inverted, color });
        return { phase: "blinked", pin, inverted, color };
      });
    const remove = (next) =>
      this._run(async () => {
        await this._call("set_led", { bridge, pin: null });
        return next;
      });
    if (dialog.phase === "blinked") {
      const didNotBlink = {
        phase: "start",
        pin: null,
        inverted: false,
        error: dialog.color
          ? "Your board uses another number, or its LED is not a color LED."
          : `Your board uses another number, or it has ${
              dialog.can_set_color ? "a color LED" : "no LED that the chip can switch"
            }.`,
      };
      return html`
        <h2 id="dialog-title">Is the LED off now?</h2>
        <p>
          It blinked three times if the number is right. Its switch in Home Assistant is off now, so
          the LED should be off too.
        </p>
        ${this._renderDialogError(dialog)}
        <div class="buttons">
          <button class="text" ?disabled=${dialog.busy} @click=${() => remove(didNotBlink)}>
            It didn't blink
          </button>
          ${dialog.color
            ? nothing
            : html`<button
                class="text"
                ?disabled=${dialog.busy}
                @click=${() => set(dialog.pin, !dialog.inverted, false)}
              >
                No, it's on
              </button>`}
          <button class="primary" ?disabled=${dialog.busy} @click=${() => this._close()}>
            Yes, it's off
          </button>
        </div>
      `;
    }
    const save = (event) => {
      event.preventDefault();
      const pin = this.renderRoot.querySelector("#pin").valueAsNumber;
      const color = this.renderRoot.querySelector("#color")?.checked ?? false;
      set(pin, !color && pin === dialog.pin && dialog.inverted, color);
    };
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Built-in LED of the bridge</h2>
      <p>
        Many boards have a small LED built in, and Home Assistant can switch it. You don't connect
        anything. Enter the number of the pin that your board uses for it, and the LED blinks three
        times. On an ESP32-C3 SuperMini it is 8.
        <a href="${DOCS}/led" target="_blank" rel="noreferrer">
          Find the number for your board</a
        >
      </p>
      <label class="field">
        <span>Pin (GPIO number)</span>
        <input
          id="pin"
          type="number"
          min="0"
          max="99"
          required
          autofocus
          autocomplete="off"
          .defaultValue=${String(dialog.pin ?? "")}
          ?disabled=${dialog.busy}
        />
      </label>
      ${dialog.can_set_color
        ? html`<label class="check">
            <input
              id="color"
              type="checkbox"
              .defaultChecked=${Boolean(dialog.color)}
              ?disabled=${dialog.busy}
            />
            <span>
              It is a color LED
              <span class="secondary">
                Most ESP32-S3 and ESP32-C6 boards have one. It is often called RGB LED.
              </span>
            </span>
          </label>`
        : nothing}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        ${dialog.pin === null
          ? nothing
          : html`<button type="button" class="text" ?disabled=${dialog.busy} @click=${() => remove()}>
              Remove
            </button>`}
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy}>
          ${dialog.busy ? "Trying" : "Blink and save"}
        </button>
      </div>
    </form>`;
  }

  _renderBackupKey(dialog) {
    if (dialog.phase === "enter") {
      const save = (event) => {
        event.preventDefault();
        const key = this.renderRoot.querySelector("#key").value;
        this._run(async () => {
          await this._call("set_backup_key", { key });
          return undefined;
        });
      };
      return html`<form @submit=${save}>
        <h2 id="dialog-title">Use another backup key</h2>
        <p>
          Enter the key that you saved from an earlier Home Assistant. It replaces the present key on
          all your bridges. Turn the earlier bridge off first, because two bridges with the same
          devices disturb each other.
        </p>
        <label class="field">
          <span>Backup key</span>
          <input id="key" autocomplete="off" autocapitalize="off" spellcheck="false" required autofocus />
        </label>
        ${this._renderDialogError(dialog)}
        <div class="buttons">
          <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
          <button class="primary" ?disabled=${dialog.busy}>Use this key</button>
        </div>
      </form>`;
    }
    const copy = () =>
      this._run(async () => {
        const { key } = await this._call("backup_key");
        try {
          await navigator.clipboard.writeText(key);
          return { copied: true };
        } catch {
          // Browsers only allow it over HTTPS, so show the key instead
          return { key };
        }
      });
    return html`
      <h2 id="dialog-title">Backup key</h2>
      <p>
        The bridge keeps an encrypted backup of its devices on the MQTT broker, and this key opens
        it. Home Assistant gives the key to a new bridge by itself, and it is part of Home
        Assistant's backups.
      </p>
      <p>
        Save a copy only if you want to be able to start over without those. Keep it secret, like a
        password.
      </p>
      ${dialog.key
        ? html`<label class="field">
            <span>Backup key</span>
            <input readonly .value=${dialog.key} @focus=${(event) => event.target.select()} />
          </label>`
        : nothing}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => (this._dialog = { ...dialog, phase: "enter", error: undefined })}>
          Use another key
        </button>
        <button class="text" @click=${() => this._close()}>Close</button>
        ${dialog.key
          ? nothing
          : html`<button class="primary" ?disabled=${dialog.busy} @click=${copy}>
              ${dialog.copied ? "Copied" : "Copy key"}
            </button>`}
      </div>
    `;
  }

  _renderFirmwareKey(dialog) {
    const key = this._data.firmware_key;
    const device = this._dialogDevice(dialog);
    const risky = Boolean(device && hasNoWayBack(device));
    const risk = risky ? this._renderRisk([device]) : nothing;
    const enter = () => (this._dialog = { ...dialog, phase: "enter", error: undefined });
    const cancel = html`<button type="button" class="text" @click=${() => this._close()}>Cancel</button>`;
    if (dialog.phase === "enter") {
      const save = (event) => {
        event.preventDefault();
        const text = this.renderRoot.querySelector("#key").value;
        this._run(async () => {
          await this._call("set_firmware_key", { key: text });
          return { phase: undefined };
        });
      };
      const read = async (event) => {
        this.renderRoot.querySelector("#key").value = await event.target.files[0].text();
      };
      return html`<form @submit=${save}>
        <h2 id="dialog-title">Use a key that you have</h2>
        <p>
          This is the file <code>firmware-key.pem</code>, from the command line tool or from another
          Home Assistant.
          ${key
            ? "It replaces the present key. Devices with the present key then take no firmware from here."
            : nothing}
        </p>
        <label class="field">
          <span>Choose the file</span>
          <input type="file" accept=".pem" @change=${read} />
        </label>
        <label class="field">
          <span>Or paste its text</span>
          <textarea id="key" rows="4" autocomplete="off" autocapitalize="off" spellcheck="false" required></textarea>
        </label>
        ${this._renderDialogError(dialog)}
        <div class="buttons">
          ${cancel}
          <button class="primary" ?disabled=${dialog.busy}>Use this key</button>
        </div>
      </form>`;
    }
    if (!key) {
      const create = () =>
        this._run(async () => {
          await this._call("create_firmware_key");
          return {};
        });
      return html`
        <h2 id="dialog-title">Updates without a cable</h2>
        <p>
          A device takes only firmware that is signed with your key, so nobody else can put
          something on it. Home Assistant can make this key and sign for you.
        </p>
        <p>
          Everybody who controls this Home Assistant, or has one of its backups, can then install
          firmware on these devices. If you don't want that,
          <a href="${DOCS}/updates#command-line" target="_blank" rel="noreferrer">keep the key on your computer</a>.
        </p>
        ${risk}
        ${this._renderDialogError(dialog)}
        <div class="buttons">
          ${cancel}
          <button class="text" @click=${enter}>I have a key</button>
          <button class="primary" ?disabled=${dialog.busy} @click=${create}>Make a key</button>
        </div>
      `;
    }
    let lines = `espnow2mqtt_device:\n  updates:\n    public_key: "${key}"`;
    if (risky) lines += "\n    accept_risk: true";
    const save = () =>
      this._run(async () => {
        const { key: text } = await this._call("firmware_key");
        const link = document.createElement("a");
        link.href = URL.createObjectURL(new Blob([text], { type: "application/x-pem-file" }));
        link.download = "firmware-key.pem";
        link.click();
        URL.revokeObjectURL(link.href);
        return {};
      });
    return html`
      <h2 id="dialog-title">${device?.update ? "Key for firmware" : "Set up the device"}</h2>
      ${device?.update
        ? html`<p>A device takes firmware from this page if it has these lines in its YAML.</p>`
        : html`<ol class="steps">
            <li>Add <code>updates</code> with this key to <code>espnow2mqtt_device</code> in its YAML.</li>
            <li>Install it over USB, for the last time.</li>
            ${risky
              ? html`<li>Press RST on the board, or unplug it and plug it in again. Until then, it takes no updates.</li>`
              : nothing}
            <li>From then on, install new firmware from this page.</li>
          </ol>`}
      ${risk}
      <label class="field">
        <span>For the YAML</span>
        <textarea id="lines" rows="4" readonly wrap="off" .value=${lines}></textarea>
      </label>
      <p class="hint">
        For Arduino, see
        <a href="${DOCS}/updates#arduino" target="_blank" rel="noreferrer">the docs</a>. Home
        Assistant's backups have the private key in them. Without it, a device takes firmware only
        over USB, so save it if you have no backups. Keep it secret, like a password.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${enter}>Change key</button>
        <button class="text" ?disabled=${dialog.busy} @click=${save}>Save key</button>
        <button class="text" @click=${() => this._close()}>Close</button>
        <button class="primary" autofocus ?disabled=${dialog.busy} @click=${() => this._copyLines(lines)}>
          ${dialog.copied ? "Copied" : "Copy lines"}
        </button>
      </div>
    `;
  }

  _renderGone() {
    return html`
      <h2 id="dialog-title">Done</h2>
      <p>It is no longer in Home Assistant.</p>
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Close</button>
      </div>
    `;
  }

  static styles = css`
    :host {
      display: block;
      min-height: 100%;
      background: var(--primary-background-color);
      color: var(--primary-text-color);
      font-family: var(--ha-font-family-body, Roboto, Noto, sans-serif);
      font-size: 14px;
      line-height: 1.45;
      -webkit-font-smoothing: antialiased;
      --good: var(--success-color, #43a047);
      --warn: var(--warning-color, #ffa600);
      --bad: var(--error-color, #db4437);
      --radius: var(--ha-card-border-radius, var(--ha-border-radius-lg, 12px));
      --line: var(--divider-color, rgba(0, 0, 0, 0.12));
      --tree-line: color-mix(in srgb, var(--secondary-text-color) 45%, transparent);
    }
    *,
    *::before {
      box-sizing: border-box;
    }
    h1,
    h2,
    p,
    dl,
    dd,
    ul,
    ol {
      margin: 0;
      padding: 0;
    }
    ul,
    ol {
      list-style: none;
    }
    h2 {
      font-size: 16px;
      font-weight: 500;
    }
    ha-icon,
    ha-state-icon {
      --mdc-icon-size: 20px;
      flex: none;
    }
    .grow {
      flex: 1;
      min-width: 0;
    }

    header {
      position: sticky;
      top: 0;
      z-index: 2;
      display: flex;
      align-items: center;
      gap: 4px;
      height: var(--header-height, 56px);
      padding: 0 8px 0 4px;
      background: var(--app-header-background-color, var(--primary-color));
      color: var(--app-header-text-color, #fff);
      border-bottom: var(--app-header-border-bottom, none);
    }
    h1 {
      flex: 1;
      min-width: 0;
      margin-left: 12px;
      overflow: hidden;
      font-size: 20px;
      font-weight: 400;
      text-overflow: ellipsis;
      white-space: nowrap;
    }
    main {
      display: flex;
      flex-direction: column;
      gap: 16px;
      max-width: 1040px;
      margin: 0 auto;
      padding: 16px 16px 96px;
    }

    button,
    .button,
    a.icon {
      display: inline-flex;
      align-items: center;
      justify-content: center;
      gap: 8px;
      min-height: 40px;
      padding: 0 16px;
      border: 0;
      border-radius: var(--ha-border-radius-pill, 9999px);
      background: color-mix(in srgb, var(--primary-color) 14%, transparent);
      color: var(--primary-text-color);
      font: inherit;
      font-weight: 500;
      text-decoration: none;
      cursor: pointer;
    }
    button:hover:not(:disabled),
    .button:hover {
      background: color-mix(in srgb, var(--primary-color) 24%, transparent);
    }
    :focus-visible {
      outline: 2px solid var(--primary-color);
      outline-offset: 2px;
    }
    button:disabled {
      opacity: 0.5;
      cursor: default;
    }
    .primary,
    button.primary:hover:not(:disabled) {
      background: var(--primary-color);
      color: var(--text-primary-color, #fff);
    }
    button.danger {
      background: color-mix(in srgb, var(--bad) 14%, transparent);
    }
    button.danger:hover:not(:disabled) {
      background: color-mix(in srgb, var(--bad) 26%, transparent);
    }
    button.text {
      background: none;
    }
    button.text:hover {
      background: color-mix(in srgb, var(--primary-color) 14%, transparent);
    }
    /* Looks like the links in a text */
    button.link,
    button.link:hover {
      min-height: 0;
      padding: 0;
      background: none;
      color: var(--primary-color);
      font: inherit;
      text-decoration: underline;
    }
    button.icon,
    a.icon {
      width: 44px;
      min-height: 44px;
      padding: 0;
      background: none;
      color: inherit;
    }
    button.icon.danger {
      background: none;
      color: var(--bad);
    }
    button.icon.danger:hover:not(:disabled) {
      background: color-mix(in srgb, var(--bad) 14%, transparent);
    }
    .icon.busy ha-icon {
      animation: turn 1.5s linear infinite;
    }
    @keyframes turn {
      to {
        transform: rotate(360deg);
      }
    }
    @media (prefers-reduced-motion: reduce) {
      .icon.busy ha-icon {
        animation: none;
      }
    }
    .icons {
      display: contents;
    }
    .icon ha-icon {
      --mdc-icon-size: 24px;
    }

    .card {
      background: var(--ha-card-background, var(--card-background-color, #fff));
      border: var(--ha-card-border-width, 1px) solid var(--ha-card-border-color, var(--line));
      border-radius: var(--radius);
      box-shadow: var(--ha-card-box-shadow, none);
      overflow: hidden;
    }
    .heading {
      display: flex;
      align-items: center;
      gap: 16px;
      min-height: 56px;
      padding: 12px 16px 8px;
    }
    .hint {
      padding: 0 16px 16px;
      color: var(--secondary-text-color);
    }
    progress {
      display: block;
      width: calc(100% - 32px);
      height: 6px;
      margin: 0 16px 12px;
      accent-color: var(--primary-color);
    }
    .firmware {
      outline: 2px dashed transparent;
      outline-offset: -6px;
    }
    .firmware.dragging {
      outline-color: var(--primary-color);
      background: color-mix(in srgb, var(--primary-color) 10%, var(--card-background-color, #fff));
    }
    .firmware .hint b {
      font-weight: 500;
    }
    .progress {
      scroll-margin: calc(var(--header-height, 56px) + 12px) 0 12px;
    }
    .firmware .error,
    .progress .error {
      margin: 0 16px 16px;
      overflow-wrap: anywhere;
    }
    .notice {
      display: flex;
      flex-direction: column;
      align-items: center;
      gap: 12px;
      padding: 40px 24px;
      text-align: center;
    }
    .notice > ha-icon {
      --mdc-icon-size: 48px;
      color: var(--secondary-text-color);
    }
    .notice p {
      max-width: 44ch;
      color: var(--secondary-text-color);
    }
    .notice p a,
    .hint a,
    .offer p a {
      color: var(--primary-color);
    }
    .loading {
      padding: 48px;
      color: var(--secondary-text-color);
      text-align: center;
    }
    .alert {
      display: flex;
      align-items: center;
      gap: 12px;
      padding: 12px 16px;
      border-radius: var(--radius);
      background: color-mix(in srgb, var(--tone) 14%, var(--card-background-color, #fff));
    }
    .alert ha-icon {
      color: var(--tone);
    }
    .alert.warn {
      --tone: var(--warn);
    }
    .alert.bad {
      --tone: var(--bad);
    }

    .badge {
      display: grid;
      place-items: center;
      width: 40px;
      height: 40px;
      flex: none;
      border-radius: 50%;
      background: color-mix(in srgb, var(--tone) 18%, transparent);
      color: var(--tone);
    }
    .badge ha-icon {
      --mdc-icon-size: 24px;
    }
    .tint {
      display: flex;
      color: var(--tone, var(--secondary-text-color));
    }
    .badge.warn,
    .tint.warn,
    .dot.warn {
      --tone: var(--warn);
    }
    .badge.idle,
    .dot.idle {
      --tone: var(--secondary-text-color);
    }
    .badge.good,
    .tint.good,
    .dot.good {
      --tone: var(--good);
    }
    .badge.bad,
    .tint.bad,
    .dot.bad {
      --tone: var(--bad);
    }
    .status {
      display: flex;
      align-items: center;
      gap: 6px;
      color: var(--secondary-text-color);
    }
    .dot {
      width: 8px;
      height: 8px;
      border-radius: 50%;
      background: var(--tone);
    }
    .pairing {
      display: flex;
      justify-content: flex-start;
      width: calc(100% - 32px);
      margin: 4px 16px 8px;
      text-align: left;
    }
    .time {
      margin-left: auto;
      font-variant-numeric: tabular-nums;
    }
    .facts {
      display: flex;
      flex-wrap: wrap;
      gap: 16px 24px;
      padding: 12px 16px 20px;
    }
    /* Each as wide as its text, and an equal share of what is left */
    .facts div {
      flex: 1 1 auto;
    }
    .facts.few {
      column-gap: 48px;
    }
    .facts.few div {
      flex-grow: 0;
    }
    dt {
      color: var(--secondary-text-color);
      font-size: 12px;
    }
    dd {
      overflow-wrap: anywhere;
      font-variant-numeric: tabular-nums;
    }

    .columns,
    .devices .row:has(.loss) {
      display: grid;
      grid-template-columns: minmax(0, 2.4fr) 1.2fr 1fr 0.9fr 1.1fr;
      align-items: center;
      gap: 16px;
      padding: 0 16px;
    }
    .columns {
      border-bottom: 1px solid var(--line);
    }
    .sort,
    button.sort:hover:not(:disabled) {
      justify-content: flex-start;
      gap: 4px;
      min-height: 36px;
      padding: 0;
      border-radius: 4px;
      background: none;
      color: var(--secondary-text-color);
      font-size: 12px;
      white-space: nowrap;
    }
    .sort.active {
      color: var(--primary-text-color);
    }
    .sort ha-icon {
      --mdc-icon-size: 14px;
    }
    li + li {
      border-top: 1px solid var(--line);
    }
    .devices .row {
      min-height: 64px;
      color: inherit;
      font-variant-numeric: tabular-nums;
      text-decoration: none;
    }
    a.row:hover,
    button.entity:hover:not(:disabled) {
      background: color-mix(in srgb, var(--primary-text-color) 5%, transparent);
    }
    .row:focus-visible {
      outline-offset: -2px;
    }
    .name strong,
    .name small {
      display: block;
      overflow: hidden;
      text-overflow: ellipsis;
      white-space: nowrap;
    }
    .name .new {
      color: var(--primary-color);
    }
    .name strong {
      font-size: 15px;
      font-weight: 500;
    }
    .name small,
    .signal small,
    .activity small,
    .unknown {
      color: var(--secondary-text-color);
      font-size: 12px;
    }
    .level,
    .battery,
    .seen {
      display: flex;
      align-items: center;
      gap: 6px;
      white-space: nowrap;
    }
    .battery ha-icon,
    .seen ha-icon {
      --mdc-icon-size: 18px;
      color: var(--secondary-text-color);
    }
    .signal {
      min-width: 0;
    }
    .signal small {
      display: block;
      overflow: hidden;
      text-overflow: ellipsis;
      white-space: nowrap;
    }
    .version {
      display: flex;
      align-items: center;
      gap: 16px;
      padding: 12px 16px;
      border-top: 1px solid var(--line);
    }
    .newer {
      display: flex;
      align-items: center;
      padding: 0 16px 12px 0;
    }
    .newer .hint {
      padding-bottom: 0;
    }
    .version .hint {
      padding: 0;
      font-size: 12px;
    }
    .name .bad {
      color: var(--bad);
    }
    .bars {
      display: inline-flex;
      align-items: flex-end;
      gap: 2px;
      height: 14px;
    }
    .bars i {
      width: 3px;
      border-radius: 1px;
      background: var(--line);
    }
    .bars i.on {
      background: var(--tone);
    }
    .device > .buttons {
      padding: 0 8px 12px;
    }
    .reading {
      display: flex;
      align-items: baseline;
      justify-content: center;
      gap: 12px;
      font-size: 20px;
    }
    .reading strong {
      font-size: 32px;
      font-weight: 500;
    }
    .readings {
      display: flex;
      align-items: flex-end;
      gap: 3px;
      height: 72px;
      margin: 12px 0;
      border-bottom: 1px solid var(--line);
    }
    .readings i {
      flex: 0 1 calc(100% / 24 - 3px);
      border-radius: 2px 2px 0 0;
      background: var(--tone);
    }
    .bars.good,
    .readings .good {
      --tone: var(--good);
    }
    .bars.warn,
    .readings .warn {
      --tone: var(--warn);
    }
    .bars.bad,
    .readings .bad {
      --tone: var(--bad);
    }
    .unit {
      display: none;
    }
    /* Tinted text alone is hard to read in light mode, so problems are bold and marked */
    .loss.warn,
    .loss.bad,
    .battery.bad,
    .seen.warn,
    dd.warn,
    dd.bad {
      font-weight: 600;
    }
    .battery.bad ha-icon,
    .loss.bad::before,
    dd.bad::before {
      color: var(--bad);
    }
    .seen.warn ha-icon {
      color: var(--warn);
    }
    .loss.warn::before,
    .loss.bad::before,
    dd.warn::before,
    dd.bad::before {
      content: "";
      display: inline-block;
      width: 8px;
      height: 8px;
      margin-right: 6px;
      border-radius: 50%;
      background: var(--warn);
    }
    .loss.bad::before,
    dd.bad::before {
      background: var(--bad);
    }
    .tabs {
      display: flex;
      padding: 2px;
      border-radius: var(--ha-border-radius-pill, 9999px);
      background: color-mix(in srgb, var(--primary-text-color) 6%, transparent);
    }
    .tabs button {
      min-height: 36px;
      padding: 0 14px;
      font-size: 13px;
    }
    .tabs button:not([aria-pressed="true"]) {
      background: none;
      color: var(--secondary-text-color);
    }

    .problems .row,
    .activity .row,
    .tree .row,
    .root {
      display: flex;
      align-items: center;
      gap: 16px;
      padding: 8px 16px;
      color: inherit;
      text-decoration: none;
    }
    .problems .row {
      min-height: 64px;
      padding: 12px 16px;
    }
    .problems strong,
    .root strong {
      font-size: 15px;
      font-weight: 500;
    }
    .problems .line {
      display: block;
    }
    .problems .row > ha-icon {
      color: var(--secondary-text-color);
    }
    .problems .tint ha-icon,
    .root ha-icon {
      --mdc-icon-size: 24px;
    }

    /* The line from a parent ends at its last child */
    .tree {
      padding: 4px 0 12px;
      border-top: 1px solid var(--line);
    }
    .root {
      min-height: 48px;
    }
    .root small {
      color: var(--secondary-text-color);
    }
    .tree ul,
    .devices .tree ul {
      padding-left: 27px;
      border: 0;
    }
    .tree li {
      position: relative;
      border: 0;
    }
    .tree li::before,
    .tree li::after {
      content: "";
      position: absolute;
      left: 0;
      background: var(--tree-line);
    }
    .tree li::before {
      top: 0;
      bottom: 0;
      width: 2px;
    }
    .tree li:last-child::before {
      bottom: auto;
      height: 26px;
    }
    .tree li::after {
      top: 25px;
      width: 14px;
      height: 2px;
    }
    .devices .tree .row {
      min-height: 52px;
      padding-left: 24px;
      font-variant-numeric: tabular-nums;
    }
    .tree .way {
      color: var(--secondary-text-color);
    }
    .search {
      display: flex;
      align-items: center;
      gap: 8px;
      width: 220px;
      height: 40px;
      padding: 0 12px;
      border-radius: var(--ha-border-radius-pill, 9999px);
      background: color-mix(in srgb, var(--primary-text-color) 6%, transparent);
      color: var(--secondary-text-color);
    }
    .sort-by {
      display: none;
    }
    .search:focus-within,
    .sort-by:focus-within {
      outline: 2px solid var(--primary-color);
    }
    .search input {
      width: 100%;
      min-width: 0;
      border: 0;
      outline: none;
      background: none;
      color: var(--primary-text-color);
      font: inherit;
    }

    .values li:first-child,
    .requests li:first-child,
    .problems li:first-child,
    .activity li:first-child {
      border-top: 1px solid var(--line);
    }
    .log ol {
      max-height: 420px;
      margin: 0 16px 12px;
      padding: 8px 12px;
      overflow: auto;
      border: 1px solid var(--line);
      border-radius: 8px;
      list-style: none;
      font-family: var(--ha-font-family-code, monospace);
      font-size: 12px;
      line-height: 1.5;
      overflow-wrap: anywhere;
    }
    .log ol li {
      display: block;
      padding: 0;
      border: 0;
    }
    .log time {
      color: var(--secondary-text-color);
    }
    .log li[data-level="warning"] {
      color: var(--warning-color, #b26a00);
    }
    .log li[data-level="error"] {
      color: var(--error-color, #b3261e);
    }
    .log li[data-level="debug"] {
      color: var(--secondary-text-color);
    }
    button.entity {
      justify-content: flex-start;
      gap: 16px;
      width: 100%;
      min-height: 52px;
      border-radius: 0;
      background: none;
      font-weight: 400;
      text-align: left;
    }
    .entity > ha-icon,
    .entity > ha-state-icon {
      --mdc-icon-size: 24px;
      color: var(--state-icon-color, var(--secondary-text-color));
    }
    .value {
      font-weight: 500;
      text-align: right;
    }
    .requests li {
      display: flex;
      flex-wrap: wrap;
      align-items: center;
      gap: 8px 16px;
      min-height: 56px;
      padding: 8px 16px;
    }
    .requests li .grow {
      flex: 1 1 240px;
      overflow-wrap: anywhere;
    }
    /* Its buttons are small enough to stay on the same line, unless it asks something */
    .requests li.link:not(.asks) .grow {
      flex-basis: 0;
    }
    /* What starts it, an arrow, and what it does */
    .rule {
      display: grid;
      grid-template-columns: minmax(0, 2fr) auto minmax(0, 3fr);
      align-items: center;
      gap: 4px 16px;
    }
    .side {
      display: flex;
      align-items: center;
      gap: 16px;
    }
    .side > ha-icon,
    .side > ha-state-icon,
    .side > .tint {
      --mdc-icon-size: 24px;
    }
    .rule ha-icon,
    .rule ha-state-icon {
      color: var(--state-icon-color, var(--secondary-text-color));
    }
    .rule .tint ha-icon {
      --mdc-icon-size: 24px;
      color: inherit;
    }
    .rule small {
      display: block;
      font-size: 13px;
    }
    .problem {
      grid-column: 1 / -1;
      padding-left: 40px;
    }
    .paused .side {
      opacity: 0.5;
    }
    .swatch {
      display: inline-block;
      width: 14px;
      height: 14px;
      border: 1px solid var(--divider-color);
      border-radius: 50%;
      vertical-align: -2px;
    }
    input.switch {
      appearance: none;
      position: relative;
      width: 36px;
      height: 20px;
      margin: 0 4px;
      flex: none;
      align-self: center;
      border-radius: 10px;
      background: color-mix(in srgb, var(--primary-text-color) 35%, transparent);
      cursor: pointer;
      transition: background 0.15s;
    }
    input.switch::after {
      content: "";
      position: absolute;
      top: 2px;
      left: 2px;
      width: 16px;
      height: 16px;
      border-radius: 50%;
      background: #fff;
      box-shadow: 0 1px 2px rgba(0, 0, 0, 0.4);
      transition: transform 0.15s;
    }
    input.switch:checked {
      background: var(--primary-color);
    }
    input.switch:checked::after {
      transform: translateX(16px);
    }
    @media (prefers-reduced-motion: reduce) {
      input.switch,
      input.switch::after {
        transition: none;
      }
    }
    .requests li > ha-icon,
    .requests small {
      color: var(--secondary-text-color);
    }
    .requests b {
      font-weight: 500;
    }
    .requests .hint {
      padding-top: 8px;
    }
    .answers {
      display: flex;
      gap: 8px;
      margin-left: auto;
    }
    /* Four of them, so that the text keeps its room */
    .link:not(.asks) .answers {
      gap: 0;
    }
    .activity .row {
      min-height: 44px;
    }
    .activity small {
      display: block;
    }
    time {
      color: var(--secondary-text-color);
    }
    time {
      flex: none;
      font-size: 12px;
      font-variant-numeric: tabular-nums;
    }
    .more {
      width: 100%;
      border-top: 1px solid var(--line);
      border-radius: 0;
    }

    .fab {
      position: fixed;
      right: calc(16px + var(--safe-area-inset-right, 0px));
      bottom: calc(16px + var(--safe-area-inset-bottom, 0px));
      z-index: 1;
      min-height: 56px;
      padding: 0 24px 0 20px;
      border-radius: var(--ha-border-radius-xl, 16px);
      box-shadow: 0 3px 10px rgba(0, 0, 0, 0.3);
    }
    .fab,
    .fab:hover:not(:disabled) {
      background: var(--primary-color);
      color: var(--text-primary-color, #fff);
    }
    .fab:disabled {
      opacity: 1;
      background: var(--disabled-color, #bdbdbd);
    }
    .fab ha-icon {
      --mdc-icon-size: 24px;
    }

    dialog {
      width: min(440px, calc(100vw - 32px));
      max-height: calc(100dvh - 32px);
      padding: 0;
      border: 0;
      border-radius: var(--ha-dialog-border-radius, var(--ha-border-radius-3xl, 24px));
      background: var(--ha-dialog-surface-background, var(--card-background-color, #fff));
      color: inherit;
    }
    dialog::backdrop {
      background: rgba(0, 0, 0, 0.5);
    }
    .sheet,
    .sheet form {
      display: flex;
      flex-direction: column;
      gap: 16px;
    }
    .sheet {
      padding: 24px;
    }
    .sheet h2 {
      font-size: 20px;
      font-weight: 400;
    }
    .sheet .hint {
      padding: 0;
    }
    .center {
      text-align: center;
    }
    .steps {
      padding-left: 20px;
      list-style: decimal;
    }
    .steps li {
      padding: 4px 0 4px 4px;
    }
    .steps li + li {
      border: 0;
    }
    summary {
      padding: 8px 0;
      cursor: pointer;
    }
    .field {
      display: block;
    }
    .field span {
      display: block;
      margin-bottom: 4px;
      color: var(--secondary-text-color);
      font-size: 12px;
    }
    .field input,
    .field textarea,
    .field select {
      width: 100%;
      height: 48px;
      padding: 0 12px;
      border: 1px solid var(--secondary-text-color);
      border-radius: var(--ha-border-radius-md, 8px);
      background: transparent;
      color: inherit;
      font: inherit;
      font-size: 16px;
    }
    .field input[type="file"] {
      padding: 10px 12px;
      font-size: 14px;
    }
    .field textarea {
      display: block;
      height: auto;
      padding: 12px;
      resize: vertical;
      font-size: 13px;
    }
    .field textarea,
    .sheet code {
      font-family: var(--ha-font-family-code, monospace);
    }
    .sheet a:not(.button) {
      color: var(--primary-color);
    }
    .names {
      padding-left: 20px;
      list-style: disc;
      overflow-wrap: anywhere;
    }
    .names li {
      border: none;
    }
    .setting {
      display: flex;
      align-items: center;
      justify-content: space-between;
      gap: 12px;
      margin-top: 16px;
    }
    .offer {
      display: flex;
      align-items: center;
      justify-content: space-between;
      gap: 16px;
      padding: 0 16px 16px;
    }
    .check {
      display: flex;
      align-items: flex-start;
      gap: 12px;
      margin-top: 16px;
    }
    .check input {
      width: 20px;
      height: 20px;
      margin: 0;
      flex: none;
      accent-color: var(--primary-color);
    }
    .offer .secondary,
    .check .secondary,
    .setting .secondary {
      display: block;
      color: var(--secondary-text-color);
    }
    .field option,
    .field optgroup {
      background: var(--card-background-color, #fff);
    }
    .legend {
      display: block;
      margin-bottom: 4px;
      color: var(--secondary-text-color);
      font-size: 12px;
    }
    /* A list to tick, which scrolls if it is long */
    .picks {
      max-height: 244px;
      overflow-y: auto;
      border: 1px solid var(--secondary-text-color);
      border-radius: var(--ha-border-radius-md, 8px);
    }
    .pick {
      display: flex;
      align-items: center;
      gap: 12px;
      min-height: 44px;
      padding: 4px 12px;
      font-size: 16px;
      cursor: pointer;
    }
    .pick + .pick {
      border-top: 1px solid var(--line);
    }
    .pick input {
      width: 20px;
      height: 20px;
      margin: 0;
      flex: none;
      accent-color: var(--primary-color);
    }
    .pick ha-icon,
    .pick ha-state-icon {
      color: var(--state-icon-color, var(--secondary-text-color));
    }
    .pick:has(:disabled) {
      color: var(--disabled-text-color, var(--secondary-text-color));
      cursor: default;
    }
    .pick:has(:focus-visible) {
      outline: 2px solid var(--primary-color);
      outline-offset: -2px;
    }
    .pick input:focus-visible {
      outline: none;
    }
    .chips {
      display: flex;
      flex-wrap: wrap;
      gap: 8px;
    }
    .chips button {
      min-height: 36px;
      padding: 0 14px;
      border: 1px solid var(--secondary-text-color);
      background: none;
    }
    .chips button[aria-pressed="true"] {
      border-color: var(--primary-color);
      background: color-mix(in srgb, var(--primary-color) 20%, transparent);
    }
    .pair {
      display: grid;
      grid-template-columns: 1fr 1fr;
      gap: 12px;
    }
    .error {
      padding: 12px 16px;
      border-radius: var(--ha-border-radius-md, 8px);
      background: color-mix(in srgb, var(--bad) 14%, transparent);
    }
    .buttons {
      display: flex;
      flex-wrap: wrap;
      justify-content: flex-end;
      gap: 8px;
    }
    .ring {
      position: relative;
      display: grid;
      place-items: center;
      width: 144px;
      height: 144px;
      margin: 8px auto;
      font-size: 32px;
      font-variant-numeric: tabular-nums;
    }
    .ring::before {
      content: "";
      position: absolute;
      inset: 0;
      border-radius: 50%;
      background: conic-gradient(var(--primary-color) var(--share), var(--line) 0);
      mask: radial-gradient(closest-side, transparent calc(100% - 9px), #000 calc(100% - 8px));
    }
    .success {
      text-align: center;
    }
    .success ha-icon {
      --mdc-icon-size: 72px;
      color: var(--good);
    }

    @media (max-width: 700px) {
      /* The button goes below the text */
      .bridge .offer {
        flex-wrap: wrap;
        justify-content: flex-end;
        gap: 12px;
      }
      .bridge .offer p {
        flex: 1 1 100%;
      }
      main {
        gap: 12px;
        padding: 12px 12px 96px;
      }
      .columns {
        display: none;
      }
      .devices .heading,
      .firmware .heading {
        flex-wrap: wrap;
        gap: 8px;
      }
      /* What it does goes below what starts it */
      .rule {
        grid-template-columns: minmax(0, 1fr);
        gap: 10px;
      }
      .rule > ha-icon {
        display: none;
      }
      /* The text needs the whole width, so the switch and the buttons go below it */
      .requests li.link:not(.asks) {
        row-gap: 0;
      }
      .requests li.link:not(.asks) .grow {
        flex-basis: 100%;
      }
      .firmware h2 {
        flex-basis: 100%;
      }
      /* Search and sorting get a line of their own */
      .devices .heading:has(.search)::before {
        content: "";
        order: 1;
        flex-basis: 100%;
      }
      .search,
      .sort-by {
        order: 2;
        flex: 1 1 0;
        width: auto;
        min-width: 0;
      }
      .sort-by {
        display: flex;
        align-items: center;
        gap: 8px;
        height: 40px;
        padding: 0 12px;
        border-radius: var(--ha-border-radius-pill, 9999px);
        background: color-mix(in srgb, var(--primary-text-color) 6%, transparent);
        color: var(--secondary-text-color);
      }
      .sort-by select {
        width: 100%;
        min-width: 0;
        border: 0;
        outline: none;
        background: none;
        color: var(--primary-text-color);
        font: inherit;
      }
      .sort-by option {
        background: var(--card-background-color, #fff);
      }
      .devices ul {
        border-top: 1px solid var(--line);
      }
      .devices li > .row:has(.loss) {
        grid-template-columns: auto auto auto 1fr;
        grid-template-areas: "name name name seen" "signal loss battery .";
        gap: 6px 16px;
        padding: 12px 16px;
      }
      .name {
        grid-area: name;
        min-width: 0;
      }
      .seen {
        grid-area: seen;
        justify-content: flex-end;
        color: var(--secondary-text-color);
        font-size: 12px;
      }
      .signal {
        grid-area: signal;
        min-width: max-content;
      }
      .signal small {
        max-width: 120px;
      }
      .loss {
        grid-area: loss;
        white-space: nowrap;
      }
      .battery {
        grid-area: battery;
      }
      .unit {
        display: inline;
      }
      .facts {
        display: grid;
        grid-template-columns: 1fr 1fr;
      }
      .icons {
        display: flex;
      }
    }
    @media (max-width: 420px) {
      /* Four icons leave no room for the text beside them */
      .device .heading {
        flex-wrap: wrap;
        row-gap: 0;
      }
      .device .heading .grow {
        flex-basis: 60%;
      }
      .device .icons {
        flex-basis: 100%;
        justify-content: flex-end;
      }
    }
    @media (max-width: 350px) {
      .unit {
        display: none;
      }
    }
  `;
}

customElements.define("espnow2mqtt-panel", Espnow2MqttPanel);
