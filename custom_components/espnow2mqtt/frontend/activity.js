// What happened lately.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import { ACTIVITY_ROWS, DOCS, icon, clock, isProblem, ACTIVITY } from "./words.js";
import { say } from "./language.js";

export const Activity = (Base) => class extends Base {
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
          ${log.on ? say`Stop` : say`Show the log`}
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
          ? say`Every line that the device writes arrives here. It stops by itself after 10 minutes.`
          : say`Read what the device writes to its log, without a cable. Each line is cut after 120 characters.`}
      </p>
    </section>`;
  }

  // What a device wrote is for somebody who looks at that device, and not for everybody. Its page
  // has the lines, and the first page only says once that there are some.
  _withoutLines(activity) {
    const lines = new Map();
    for (const a of activity) if (a.type === "logged") lines.set(a.mac, [...(lines.get(a.mac) ?? []), a]);
    return activity
      .filter((a) => a.type !== "logged" || a === lines.get(a.mac).at(-1))
      .map((a) => (a.type === "logged" ? { ...a, lines: lines.get(a.mac).length } : a));
  }

  _renderWarnings(activity) {
    const lines = activity.filter((a) => a.type === "logged").reverse();
    if (!lines.length) return nothing;
    return html`<section class="card log">
      <div class="heading"><h2>Warnings in its log</h2></div>
      <ol>
        ${lines.map(
          (a) => html`<li data-level=${a.level}>
            <time datetime=${a.time}>${this._when(a.time)}</time> ${a.message}
            ${a.times ? html`<small>${a.times} times since ${this._when(a.since)}</small>` : nothing}
          </li>`,
        )}
      </ol>
      <p class="hint">
        The device wrote these lines. They help if something on it doesn't work, such as
        <a href="${DOCS}/troubleshooting#no-value" target="_blank" rel="noreferrer">a sensor without a value</a>.
      </p>
    </section>`;
  }

  _renderActivity(activity, linked = false) {
    // A tab that is open during an update still has the old page, and gets entries that it doesn't know
    const known = activity.filter((entry) => entry.type in ACTIVITY);
    const newest = (linked ? this._withoutLines(known) : known.filter((a) => a.type !== "logged")).reverse();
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
      bridge: bridge ? this._bridgeName(bridge) : say`Bridge`,
      isOnlyBridge: !bridge,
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
};
