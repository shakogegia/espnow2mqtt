// The page of one device.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { MAKERS, boardOf, sleepCurrent } from "./boards.js";
import { html, nothing } from "./lit.js";
import {
  HOME, DOCS, LOW_BATTERY, icon, number, signal, lossTone, ago, awakeText, sleepText, batteryLife, lifeText,
  leftText, longerText, macWithColons, ESPHOME_SETTINGS,
} from "./words.js";

export const Device = (Base) => class extends Base {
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
    const loss = device.loss === null ? missing : `${device.loss}%`;
    const manyBridges = this._data.bridges.length > 1 && bridge;
    const receiver = manyBridges ? this._bridgeName(bridge) : "Bridge";
    const direct = device.long_range ? `${receiver}, in Long Range mode` : receiver;
    const facts = [
      [
        near ? `Signal at ${near}` : "Signal",
        strength ? `${strength.word}, ${rssi} dBm` : this._noSignal(device),
        strength?.tone === "good" ? "" : strength?.tone,
      ],
      ["Packet loss", loss, lossTone(device.loss)],
      ["Connected through", this._viaText(device) ?? (device.route ? direct : "Unknown")],
      this._canChooseConnection(device) && ["Connection", this._connectionText(device)],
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
      ${bridge && !bridge.online && this._data.mqtt_connected
        ? this._renderAlert(
            "bad",
            html`The bridge is offline, so nothing new arrives from this device.
              <a href=${HOME} @click=${(event) => this._link(event, HOME)}>What to do</a>`,
          )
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
                !this._isQuiet(device) && sleepText(device),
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
        <div class="buttons">
          ${bridge?.online
            ? html`<button class="text" @click=${() => this._openPlace(device.mac)}>
                Find a good place
              </button>`
            : nothing}
          <button
            class="text"
            @click=${() => (this._dialog = { kind: "device-settings", mac: device.mac })}
          >
            Settings
          </button>
          <button
            class="text danger"
            @click=${() => (this._dialog = { kind: "forget", mac: device.mac, phase: "ask" })}
          >
            Forget device
          </button>
        </div>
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
      ${this._renderLog(device)} ${this._renderWarnings(activity)} ${this._renderActivity(activity)}
    `;
  }

  _renderBatteryLife(device) {
    if (!device.awake_ms) return nothing;
    const life = batteryLife(device);
    const current = sleepCurrent(device.battery);
    const [awake, asleep] = life ? [life.awake, life.asleep].map((part) => Math.round(part * 100)) : [];
    const left = leftText(device, this._battery(device));
    const missing = device.battery
      ? "It isn't clear yet how often the device wakes. The estimate appears after a few more regular reports."
      : "Say which battery the device has, to see about how many months that is.";
    return html`<section class="card">
      <div class="heading">
        <h2 class="grow">
          ${left
            ? `Its battery has ${left}`
            : life
              ? `Its battery lasts ${lifeText(life.days)}`
              : "How long does its battery last?"}
        </h2>
        <button
          class=${device.battery ? "text" : ""}
          @click=${() => (this._dialog = { kind: "battery", mac: device.mac })}
        >
          ${device.battery ? "Change" : "Estimate"}
        </button>
      </div>
      <p class="hint">
        ${life
          ? html`This is an estimate. A full lithium battery with ${device.battery.capacity} mAh lasts
              ${lifeText(life.days)}${left ? `, and this one is at ${this._battery(device)}%` : nothing}.
              Of its power, ${awake}% goes to the time awake and ${asleep}% to deep sleep at ${current} µA.
              The other ${100 - awake - asleep}% is what a battery loses by itself.
              ${device.learns_wakes
                ? "The page still learns how often the device wakes, so this gets steadier in one or two days."
                : longerText(device)}
              <a href="${DOCS}/battery#make-the-battery-last" target="_blank" rel="noreferrer"
                >More about it</a
              >`
          : missing}
      </p>
    </section>`;
  }

  _renderBatteryDialog(dialog) {
    const device = this._dialogDevice(dialog);
    if (!device) return this._renderGone();
    const save = (event) => {
      event.preventDefault();
      const field = (id) => this.renderRoot.querySelector(id);
      const battery = {
        capacity: field("#capacity").valueAsNumber,
        sleep_current: field("#sleep-current").valueAsNumber,
      };
      if (field("#battery-board").value) battery.board = field("#battery-board").value;
      this._run(async () => {
        await this._call("set_battery", { mac: device.mac, ...battery });
        return undefined;
      });
    };
    const chosen = boardOf(device.battery)?.id;
    // The number belongs to the board, until somebody types another one
    const pick = ({ target }) => {
      const field = this.renderRoot.querySelector("#sleep-current");
      const board = boardOf({ board: target.value });
      if (board) field.value = board.current;
      else field.select();
    };
    const type = ({ target }) => {
      const list = this.renderRoot.querySelector("#battery-board");
      if (boardOf({ board: list.value })?.current !== target.valueAsNumber) list.value = "";
    };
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
          .defaultValue=${device.battery?.capacity ?? ""}
          autofocus
        />
      </label>
      <label class="field">
        <span>Board</span>
        <select id="battery-board" @change=${pick}>
          <option value="">Enter my own value</option>
          ${MAKERS.map(
            ({ maker, boards }) => html`<optgroup label=${maker}>
              ${boards.map(
                ({ id, name }) =>
                  html`<option value=${id} .selected=${id === chosen}>${name}</option>`,
              )}
            </optgroup>`,
          )}
        </select>
      </label>
      <label class="field">
        <span>Current in deep sleep (µA)</span>
        <input
          id="sleep-current"
          type="number"
          min="1"
          max="1000000"
          required
          .defaultValue=${sleepCurrent(device.battery) ?? ""}
          @input=${type}
        />
      </label>
      <p class="hint">
        The value of a board is typical, and yours can differ. For an exact one,
        <a href="${DOCS}/battery#measure-deep-sleep" target="_blank" rel="noreferrer">measure it</a>.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy}>Save</button>
      </div>
    </form>`;
  }

  // Without a relay, there is only one way
  _canChooseConnection(device) {
    return Boolean(device.connection) || this._relaysFor(device).length > 0;
  }

  _renderDeviceSettings(dialog) {
    const device = this._dialogDevice(dialog);
    if (!device) return this._renderGone();
    const canChoose = this._bridge(device.bridge)?.online && this._canChooseConnection(device);
    return html`
      <h2 id="dialog-title">Settings of ${this._name(device)}</h2>
      ${canChoose
        ? html`<p class="setting">
            <span>
              Connection
              <span class="secondary">${this._connectionText(device)}</span>
            </span>
            <button
              class="text"
              @click=${() => (this._dialog = { kind: "connection", mac: device.mac })}
            >
              Change
            </button>
          </p>`
        : nothing}
      ${this._data.bridges.length > 1
        ? html`<p class="setting">
            <span>
              Bridge
              <span class="secondary">${this._bridgeName(this._bridge(device.bridge))}</span>
            </span>
            <button class="text" @click=${() => this._openMove(device)}>Move</button>
          </p>`
        : nothing}
      <p class="setting">
        <span>
          Another board
          <span class="secondary">A new board takes over the entities and their history</span>
        </span>
        <button class="text" @click=${() => this._openReplaceDevice(device.mac)}>Replace</button>
      </p>
      ${device.update && this._data.firmware_key
        ? html`<p class="setting">
            <span>
              Key for updates
              <span class="secondary">What the device has in its YAML to take updates without a cable</span>
            </span>
            <button class="text" @click=${() => this._openFirmwareKey(device)}>Show</button>
          </p>`
        : nothing}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Close</button>
      </div>
    `;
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
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Connection of ${this._name(device)}</h2>
      <p>
        With <strong>Automatic</strong>, the device finds the best way by itself. That is right for
        almost every device.
      </p>
      <label class="field">
        <span>Connection</span>
        <select id="connection" ?disabled=${dialog.busy || !canSet} autofocus>
          ${this._waysFor(device).map(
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

  // A device that ESPHome's integration had over Wi-Fi is in Home Assistant twice
  _renderBefore({ mac, before }) {
    if (!before) return nothing;
    if (before.waits) {
      // Only the user removes what ESPHome's integration has
      return html`<section class="card">
        <h2>Now delete the old ${before.name}</h2>
        <p class="hint">
          Open
          <a href=${ESPHOME_SETTINGS} @click=${(event) => this._link(event, ESPHOME_SETTINGS)}>ESPHome</a>
          under Settings > Devices & services, and delete ${before.name} there. This device takes
          over its entity IDs and its history as soon as the old one is gone.
        </p>
      </section>`;
    }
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
};
