// Direct control without names: press the button that you mean, and let a light blink to see
// which one it is. Both only use what Home Assistant knows and can do anyway.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { html, nothing } from "./lit.js";
import { ago, icon } from "./words.js";

const HEARD_ROWS = 4;
const BLINK_MS = 1000; // long enough for a light that dims slowly, and for the way of a command

export const ListenAndBlink = (Base) => class extends Base {
  // Listens as long as the dialog waits for a choice, because it costs nothing
  _listen() {
    this._now = Date.now();
    this._dialog = { ...this._dialog, heard: [] };
    this._focusInDialog(".listen");
  }

  // Whoever uses the keyboard goes on from here, because the button is gone
  _focusInDialog(selector) {
    this.updateComplete.then(() => this.renderRoot.querySelector(`dialog ${selector}`)?.focus());
  }

  // What has changed since the last time that Home Assistant said something. One entry for each
  // kind of press and each state, and the newest first
  _hear(before) {
    const { heard, bridge } = this._dialog;
    const at = Date.now();
    const news = this._data.devices
      .filter((device) => device.bridge === bridge)
      .flatMap((device) => device.entities.map((entity) => ({ device, entity })))
      .map(({ device, entity }) => ({
        mac: device.mac,
        key: entity.key,
        when: this._whatHappened(entity, before.states[entity.entity_id], this.hass.states[entity.entity_id]),
        at,
      }))
      .filter((h) => h.when);
    if (!news.length) return;
    const isSame = (a, b) => a.mac === b.mac && a.key === b.key && a.when === b.when;
    this._now = at;
    this._dialog = {
      ...this._dialog,
      heard: [...news, ...heard.filter((h) => !news.some((n) => isSame(n, h)))],
    };
  }

  _whatHappened(entity, before, state) {
    if (!before || !state || before.state === state.state) return undefined;
    if (["unknown", "unavailable"].includes(state.state)) return undefined;
    if (entity.trigger === "event") {
      // A button that is back in reach has its last press again, which can be days old
      const isNew = Math.abs(Date.parse(state.last_changed) - Date.parse(state.state)) < 5000;
      return isNew ? state.attributes.event_type : undefined;
    }
    return { state: state.state, value: "value" }[entity.trigger];
  }

  _renderListen(dialog, triggers, use) {
    if (!dialog.heard) {
      if (triggers.length < 2) return nothing;
      return html`<div>
        <button type="button" class="link" ?disabled=${dialog.busy} @click=${() => this._listen()}>
          Find it by pressing the button
        </button>
      </div>`;
    }
    // A sensor that measures reports by itself, so it doesn't push away what somebody just pressed
    const isValue = (h) => h.when === "value";
    const heard = [...dialog.heard.filter((h) => !isValue(h)), ...dialog.heard.filter(isValue)]
      .map((h) => ({
        ...h,
        trigger: triggers.find(
          (t) => t.device.mac === h.mac && t.key === h.key && (isValue(h) || t.when === h.when),
        ),
      }))
      .filter((h) => h.trigger)
      .slice(0, HEARD_ROWS);
    const only =
      this._data.bridges.length > 1
        ? ` Only what ${this._bridgeName(this._bridge(dialog.bridge))} hears shows up here.`
        : "";
    return html`<div class="listen" role="group" aria-labelledby="link-listen" tabindex="-1">
      <p id="link-listen">
        ${icon("access-point")}
        <span class="grow">Press the button now, or let the sensor notice something.</span>
      </p>
      <ul aria-live="polite" aria-relevant="additions">
        ${heard.map(
          (h, i) => html`<li>
            ${this._renderStateIcon(h.trigger.entity, "gesture-tap")}
            <span class="grow">
              <b>${this._entityName(h.mac, h.key)}</b> ${this._saidNow(h)}
              <small>${this._heardAgo(h.at)}</small>
            </span>
            <button
              type="button"
              class=${i ? "" : "primary"}
              ?disabled=${dialog.busy}
              aria-label="Use ${this._entityName(h.mac, h.key)} ${this._saidNow(h)}"
              @click=${() => {
                use(h.trigger);
                this._focusInDialog("#link-when");
              }}
            >
              Use
            </button>
          </li>`,
        )}
      </ul>
      ${heard.length
        ? nothing
        : html`<p class="hint">
            Nothing yet. A sensor on a battery reports only now and then, so choose it from the list
            above.${only}
          </p>`}
    </div>`;
  }

  _saidNow({ when, trigger }) {
    if (trigger.kind === "state") return this._stateName(trigger.entity, when);
    if (trigger.kind === "event") return when;
    const state = this.hass.states[trigger.entity.entity_id];
    return state ? this.hass.formatEntityState(state) : "";
  }

  _heardAgo(at) {
    const seconds = Math.round((this._now - at) / 1000);
    if (seconds < 2) return "Just now";
    return seconds < 60 ? `${seconds} seconds ago` : ago(new Date(at).toISOString(), this._now);
  }

  // Only what shows it, and what is on or off for sure, so that it can be the same afterwards
  _canBlink({ device, entity }) {
    return (
      ["light", "switch"].includes(entity.platform) &&
      device.awake &&
      !this._isQuiet(device) &&
      ["on", "off"].includes(this.hass.states[entity.entity_id]?.state)
    );
  }

  // Goes on if the dialog closes meanwhile, or the light would stay as it is not
  async _blink({ entity_id: id, platform }) {
    const isOn = this.hass.states[id].state === "on";
    const turn = (on) => this.hass.callService(platform, on ? "turn_on" : "turn_off", { entity_id: id });
    this._blinking = id;
    try {
      await turn(!isOn);
      await new Promise((resolve) => setTimeout(resolve, BLINK_MS));
      await turn(isOn);
    } catch (error) {
      this._fire("hass-notification", { message: error.message });
    }
    this._blinking = undefined;
  }

  _renderBlink(control, name) {
    const isNow = this._blinking === control.entity.entity_id;
    return html`<button
      type="button"
      class="text"
      ?disabled=${Boolean(this._blinking)}
      aria-label="Blink ${name}"
      @click=${() => this._blink(control.entity)}
    >
      ${isNow ? "Blinks now" : "Blink"}
    </button>`;
  }
};
