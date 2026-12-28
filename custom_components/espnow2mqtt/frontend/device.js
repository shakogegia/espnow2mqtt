// The page of one device.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import {
  HOME, DOCS, LOW_BATTERY, icon, number, signal, lossTone, ago, awakeText, batteryLife, lifeText, macWithColons,
  percentText,
} from "./words.js";
import { say } from "./language.js";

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
    const missing = device.rssi === null ? say`Unknown` : say`Measuring`;
    const loss = device.loss === null ? missing : percentText(device.loss);
    const manyBridges = this._data.bridges.length > 1 && bridge;
    const receiver = manyBridges ? this._bridgeName(bridge) : say`Bridge`;
    const direct = device.long_range ? say`${receiver}, in Long Range mode` : receiver;
    const facts = [
      [
        near ? say`Signal at ${near}` : say`Signal`,
        strength ? `${strength.word}, ${rssi} dBm` : via ? say`Not measured` : say`Unknown`,
        strength?.tone === "good" ? "" : strength?.tone,
      ],
      [say`Packet loss`, loss, lossTone(device.loss)],
      [say`Connected through`, this._viaText(device) ?? (device.route ? direct : say`Unknown`)],
      this._canChooseConnection(device) && [say`Connection`, this._connectionText(device)],
      battery !== null && [say`Battery`, percentText(battery), battery < LOW_BATTERY ? "bad" : ""],
      device.awake_ms && [say`Awake`, awakeText(device)],
      (device.update || device.sw_version) && [
        say`Firmware`,
        device.update ? this._version(device.update.installed) : device.sw_version,
      ],
      ["espnow2mqtt", device.library || say`Unknown`],
      [say`Address`, macWithColons(device.mac)],
      manyBridges && (via || !device.route) && [say`Bridge`, this._bridgeName(bridge)],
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
            <h2>${device.model || say`Device`}</h2>
            <p class="status">
              <span class="dot ${tone}"></span>
              ${[
                device.last_seen
                  ? say`Seen ${ago(device.last_seen, this._now).toLowerCase()}`
                  : say`Not seen yet`,
                this._area(device),
              ]
                .filter(Boolean)
                .join(" · ")}
            </p>
          </div>
          <div class="icons">
            ${this._identify(device)
              ? this._renderIconButton("crosshairs-question", say`Show which one it is`, () =>
                  this._showWhichOne(device),
                )
              : nothing}
            ${device.device_id
              ? html`${this._renderIconButton("pencil-outline", say`Edit`, () =>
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
          ? html`<p class="hint">${this._whyNoSignal(device)}</p>`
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
    if (!device.awake_ms || !(device.wakes_every || device.interval)) return nothing;
    const life = batteryLife(device);
    const { capacity, sleep_current: current } = device.battery ?? {};
    const awake = life && Math.round(life.awake * 100);
    return html`<section class="card">
      <div class="heading">
        <h2 class="grow">
          ${life ? say`Its battery lasts ${lifeText(life.days)}` : say`How long does its battery last?`}
        </h2>
        <button
          class=${life ? "text" : ""}
          @click=${() => (this._dialog = { kind: "battery", mac: device.mac })}
        >
          ${life ? say`Change` : say`Estimate`}
        </button>
      </div>
      <p class="hint">
        ${life
          ? html`This is an estimate for a full lithium battery with ${capacity} mAh and ${current} µA
              in deep sleep. The device uses ${percentText(awake)} of its power while it is awake, and
              ${percentText(100 - awake)} in deep sleep.
              ${awake >= 50
                ? say`To make it last longer, let the device sleep for longer or wake for a shorter time.`
                : say`To make it last longer, use a board that needs less in deep sleep.`}
              <a href="${DOCS}/battery#make-the-battery-last" target="_blank" rel="noreferrer"
                >More about it</a
              >`
          : say`Say which battery the device has, to see about how many months that is.`}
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
          ? device.awake
            ? say`If the way that you choose doesn't work, the device uses another one until it does. The change shows after its next reports. An update always takes the best way.`
            : say`If the way that you choose doesn't work, the device uses another one until it does. The device sleeps, so the change shows after its next reports. An update always takes the best way.`
          : bridge
            ? say`To choose, ${this._bridgeName(bridge)} needs a newer version. Install its update first.`
            : say`To choose, the bridge needs a newer version. Install its update first.`}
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
    let text = say`Disabled`;
    if (state) {
      const isTime = /^\d{4}-\d\d-\d\dT/.test(state.state);
      const isKnown = !["unknown", "unavailable"].includes(state.state);
      if (state.entity_id.startsWith("button.")) text = say`Button`;
      else if (state.attributes.mode === "password" && isKnown) text = "••••••••";
      else if (isTime) text = ago(state.state, this._now);
      else if (state.entity_id.startsWith("event.") && state.state === "unknown") {
        const isPressed = ["button", "doorbell"].includes(state.attributes.device_class);
        text = isPressed ? say`Not pressed yet` : say`Nothing yet`;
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
