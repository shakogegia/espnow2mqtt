// The dialogs that add a device or a bridge.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import {
  HOME, DOCS, PERMIT_JOIN_SECONDS, ANSWER_MS, icon, clock, macWithColons, NEW_CHIPS, NO_EXAMPLES, EXAMPLES,
  refusal, changes,
} from "./words.js";
import { say, sayMarked } from "./language.js";
import { sayBridge } from "./bridge-texts.js";

export const Pairing = (Base) => class extends Base {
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
        this._dialog = { ...this._dialog, phase: "start", error: say`The bridge didn't answer. Try again.` };
      }, ANSWER_MS);
      // The bridge can open pairing before this answer arrives
      const open = this._bridge(bridge)?.pairing.status === "open";
      return { phase: open ? "open" : "waiting" };
    });
  }

  _renderPairing(dialog) {
    const bridge = this._bridge(dialog.bridge);
    if (!bridge) return this._renderPairingProblem(say`The bridge is gone.`);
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
                  html`<option value=${b.name} .selected=${b.name === bridge.name}>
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
          ${this._data.has_esphome ? say`Create it in ESPHome` : say`Prepare it in ESPHome`}</button
        >
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${waiting || !bridge.online}>
          ${waiting ? say`Starting` : say`Start pairing`}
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
              html`<option value=${chip} .selected=${chip === dialog.chip}>${name}</option>`,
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
              <option value="" .selected=${!dialog.example}>Something else</option>
              ${Object.entries(EXAMPLES).map(
                ([power, examples]) =>
                  html`<optgroup label=${sayMarked(power)}>
                    ${Object.entries(examples).map(
                      ([example, text]) =>
                        html`<option value=${example} .selected=${example === dialog.example}>
                          ${sayMarked(text)}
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
            </p>
            <p>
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
          ${dialog.busy ? say`Creating` : say`Create`}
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
        <li>Connect the board over USB. Select <b>Install</b> and then <b>Plug into this computer</b>.</li>
        <li>Come back here and pair it.</li>
      </ol>
      <div class="buttons">
        <button class="text" @click=${() => this._openPairing(bridge)}>Pair it</button>
        ${this._renderESPHomeLink(file, say`Open ESPHome`, "button primary")}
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
          Add these lines to its YAML, and remove <code>wifi</code>, <code>api</code>,
          <code>ota</code> and <code>captive_portal</code>. For a device that is on Wi-Fi so far,
          <a href=${converter} target="_blank" rel="noreferrer">the website does that for you</a>.
        </li>
        <li>${key ? say`Install it over USB. Later updates need no cable.` : say`Install it over USB.`}</li>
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
      ${this._data.has_esphome
        ? nothing
        : html`<p class="hint">
            If you
            <a href="${DOCS}/updates#esphome-address" target="_blank" rel="noreferrer">enter the address of your ESPHome</a>,
            this page can make the whole config for a new device.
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
          ${dialog.copied ? say`Copied` : say`Copy lines`}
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
        say`Do you have the backup key?`,
        say`This bridge found a backup of earlier devices that it can't open. With the key, they all come back, but only if you enter it before you pair a device.`,
        say`Enter the key`,
        () => this._openBackupKey("enter"),
      );
    }
    const old = this._data.bridges.find(
      (b) => !b.online && this._deviceCount(b) && this._successors(b).includes(bridge),
    );
    if (!old) return undefined;
    const [name, devices] = [this._bridgeName(bridge), this._deviceCount(old)];
    return this._renderPairingChoice(
      say`Does this bridge replace ${this._bridgeName(old)}?`,
      devices === 1
        ? say`That one is offline. ${name} can take over its 1 device, but only before you pair a device with it.`
        : say`That one is offline. ${name} can take over its ${devices} devices, but only before you pair a device with it.`,
      say`Replace`,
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
        <a href="${DOCS}/pairing#pair-a-device-again" target="_blank" rel="noreferrer">Show how</a>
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
            ? say`The device ${macWithColons(mac)} didn't finish pairing. If it has a pairing code, enter the same one here. Then try again, and take the device's power off and on.`
            : say`No device asked to pair within 2 minutes. Check that it has power and is close to the bridge. If it was paired before, it doesn't look for a bridge by itself, so start pairing on it, for example with its BOOT button.`,
          refused: this._refusal(bridge, message),
        }[status] ?? say`Pairing was stopped.`,
      );
    }
    if (message) {
      return this._renderPairingProblem(
        say`The device paired, but the bridge can't use its description: ${sayBridge(message)}. Update the device's firmware, then pair it again.`,
        say`Paired, but not ready`,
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

  _renderPairingProblem(text, title = say`No device paired`) {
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
};
