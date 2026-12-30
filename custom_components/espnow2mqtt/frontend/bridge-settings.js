// The settings of a bridge: its LED, antenna, channel, connection and keys.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { html, nothing } from "./lit.js";
import {
  DOCS, number, hasNoWayBack, count, SETTINGS, USB_STEPS, ANTENNA_BOARDS, channelGroups, MORE_CHANNELS,
  CHANNEL_REASONS,
} from "./words.js";

export const BridgeSettings = (Base) => class extends Base {
  // Only what this bridge can do. Without anything, its card has no button for them
  _settings(bridge) {
    return [
      this._renderLedSetting(bridge),
      this._renderAntennaSetting(bridge),
      this._renderChannelSetting(bridge),
      this._renderLongRangeSetting(bridge),
      this._renderCableSetting(bridge),
      this._renderWifiSetting(bridge),
      this._data.has_backup_key ? this._renderBackupSetting() : nothing,
      this._renderReplaceSetting(bridge),
    ].filter((setting) => setting !== nothing);
  }

  _renderSettings(dialog) {
    const bridge = this._bridge(dialog.bridge);
    if (!bridge) return this._renderGone();
    return html`
      <h2 id="dialog-title">Settings of ${this._bridgeName(bridge)}</h2>
      ${this._settings(bridge)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Close</button>
      </div>
    `;
  }

  _openLed({ name, led }) {
    this._dialog = { ...led, kind: "led", bridge: name };
  }

  _renderLedSetting(bridge) {
    if (!bridge.online || !bridge.led?.can_set) return nothing;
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
    if (!bridge.online || !bridge.antenna?.can_set) return nothing;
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
              html`<option value=${i} .selected=${i === dialog.board}>${name}</option>`,
          )}
          <option value="-1" .selected=${!board}>Another board</option>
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
    if (!bridge.online || !bridge.can_set_channel) return nothing;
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

  // Only a newer firmware says it, and only on a chip that has this mode
  _renderLongRangeSetting(bridge) {
    if (!bridge.online || typeof bridge.health.long_range !== "boolean") return nothing;
    const isOn = bridge.health.long_range;
    return html`<p class="setting">
      <span>
        Long Range mode
        <span class="secondary">${isOn ? "On" : "Off. For devices that are far away"}</span>
      </span>
      <button
        type="button"
        class="text"
        @click=${() => (this._dialog = { kind: "long-range", bridge: bridge.name, turnOn: !isOn })}
      >
        ${isOn ? "Turn off" : "Turn on"}
      </button>
    </p>`;
  }

  _renderLongRange({ bridge, turnOn, ...dialog }) {
    const set = () =>
      this._run(async () => {
        await this._call("set_long_range", { bridge, on: turnOn });
        return undefined;
      });
    return html`
      <h2 id="dialog-title">Turn Long Range mode ${turnOn ? "on" : "off"}?</h2>
      ${turnOn
        ? html`<p>
              Most ESP32s have a slow radio mode that reaches about twice as far. The bridge then
              also hears devices that send in it. All other devices work as before.
            </p>
            <p>
              A device only uses it if its own firmware asks for it.
              <a href="${DOCS}/range#long-range-mode" target="_blank" rel="noreferrer">How to do that</a>
            </p>`
        : html`<p>
            Devices that use this mode go back to the normal one by themselves. Some of them may then
            be too far away.
          </p>`}
      <p class="hint">
        The bridge restarts, which takes about a minute.
        ${turnOn ? "If it can't connect again with this mode, it turns the mode off after 5 minutes." : nothing}
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy} @click=${set}>
          ${turnOn ? "Turn on" : "Turn off"}
        </button>
      </div>
    `;
  }

  _renderCableSetting(bridge) {
    if (!bridge.online || !bridge.can_use_cable) return nothing;
    return html`<p class="setting">
      <span>
        USB cable
        <span class="secondary">Works without Wi-Fi, at the computer that runs Home Assistant</span>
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
    if (!bridge.online || !this._usb(bridge)?.can_use_wifi) return nothing;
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
  async _useWifi(usb, ssid, password, login) {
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
    let step = await send("POST", `/${flow}`, { next_step_id: "wifi" });
    // It asks for the MQTT login first, until a bridge has connected with one
    if (step.step_id === "login") {
      if (!login) {
        await send("DELETE", `/${flow}`);
        return { error: "Home Assistant needs the MQTT login for the bridge first. Close this and open it again." };
      }
      await send("POST", `/${flow}`, login);
    }
    step = await send("POST", `/${flow}`, { ssid, password });
    while (step.type.startsWith("progress")) {
      await new Promise((resolve) => setTimeout(resolve, 1000));
      step = await send("GET", `/${flow}`);
    }
    if (step.type === "abort") return { phase: "done" };
    await send("DELETE", `/${flow}`);
    const localize = await this.hass.loadBackendTranslation("config_subentries", "espnow2mqtt");
    const key = `component.espnow2mqtt.config_subentries.usb_bridge.error.${step.errors.base}`;
    const error = localize(key, step.description_placeholders) || "Something went wrong.";
    // Without a login from an earlier bridge, the fields for it are in the dialog
    const change =
      step.errors.base === "no_mqtt" && !login
        ? " To change the MQTT login, open the settings of ESP-NOW and select Reconfigure."
        : "";
    return { error: error + change };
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
    // Home Assistant keeps the login that the first bridge on Wi-Fi connected with
    const asksLogin = !this._data.has_mqtt_login;
    const start = (event) => {
      event.preventDefault();
      const value = (id) => this.renderRoot.querySelector(id).value;
      const login = asksLogin
        ? Object.fromEntries(
            [
              ["host", value("#mqtt-host").trim()],
              ["port", Number(value("#mqtt-port")) || 1883],
              ["username", value("#mqtt-username").trim()],
              ["password", value("#mqtt-password")],
            ].filter(([, entered]) => entered !== ""),
          )
        : undefined;
      this._run(() => this._useWifi(this._usb(bridge), value("#ssid"), value("#password"), login));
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
      ${asksLogin
        ? html`<p>
              On Wi-Fi, the bridge connects to your MQTT broker by itself. Enter the broker and a login
              for it.
            </p>
            <label class="field">
              <span>Broker</span>
              <input id="mqtt-host" maxlength="253" autocomplete="off" ?disabled=${dialog.busy} />
            </label>
            <label class="field">
              <span>Port</span>
              <input
                id="mqtt-port"
                type="number"
                min="1"
                max="65535"
                value="1883"
                required
                ?disabled=${dialog.busy}
              />
            </label>
            <label class="field">
              <span>User name</span>
              <input id="mqtt-username" maxlength="256" autocomplete="off" ?disabled=${dialog.busy} />
            </label>
            <label class="field">
              <span>Password for MQTT</span>
              <input
                id="mqtt-password"
                type="password"
                maxlength="256"
                autocomplete="off"
                ?disabled=${dialog.busy}
              />
            </label>
            <p class="hint">
              Leave the broker empty if it runs on the computer of Home Assistant. Home Assistant keeps
              this login for your next bridge.
            </p>`
        : nothing}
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
    if (!this._deviceCount(bridge)) return nothing;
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
    const { more_channels: more, health } = this._bridge(dialog.bridge) ?? {};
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
          ${channelGroups(more, health?.channel).map(
            ([label, channels]) => html`<optgroup label=${label}>
              ${channels.map(
                (number) => html`<option value=${number} .selected=${number === dialog.channel}>
                  ${number}${number in networks ? ` (${count(networks[number], "network")} nearby)` : ""}
                </option>`,
              )}
            </optgroup>`,
          )}
        </select>
      </label>
      ${advice ? html`<p class="hint" role="status">${advice}</p>` : nothing}
      <p class="hint">
        ${MORE_CHANNELS[more] ?? nothing}
        <a href="${DOCS}/bridge#channels-12-and-13" target="_blank" rel="noreferrer">More about this</a>
      </p>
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
};
