// New firmware for devices and bridges: what is new, builds, installs and uploads.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import { DOMAIN, DOCS, BACK_AFTER, number, release, isNewer, hasNoWayBack, SETTINGS, changes, percentText } from "./words.js";
import { say } from "./language.js";
import { sayBridge } from "./bridge-texts.js";

export const Firmware = (Base) => class extends Base {
  // ESPHome numbers a build by its time if the YAML has no number, and a date is easier to read
  _version(text) {
    return text.replace(/build (\d{10})\b/, (_, time) => say`build from ${this._when(time * 1000)}`);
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

  // A bridge refuses a device with something that came after its own version
  _bridgeFirst(devices) {
    const isOlder = ({ bridge }) => isNewer(this._newest(), this._bridge(bridge)?.health.version);
    return devices.some(isOlder) ? say`Update the bridge first.` : nothing;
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
      // The card for new firmware brings both then
      if (device.changed_file) return nothing;
      const { ready } = this._toBuild([device]);
      return html`<div class="newer">
        <p class="hint grow">
          espnow2mqtt ${newest} is out. This device works without it. ${this._bridgeFirst([device])}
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
    let how = say`To update, build its firmware again and install it over USB.`;
    if (device.sw_version === device.library) {
      how = say`To update, install it from your browser again, over USB.`;
    } else if (device.update) {
      how = this._data.firmware_key
        ? say`To update, build its firmware again and install it below.`
        : say`To update, build its firmware again and install it over ESP-NOW.`;
    }
    return html`<p class="hint">
      espnow2mqtt ${newest} is out. This device works without it. ${this._bridgeFirst([device])}
      ${how}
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
    if (!running) return say`Its update failed`;
    return percent === null ? say`Waiting for its new firmware` : say`Building its firmware: ${percentText(percent)}`;
  }

  _firmwareHint(device) {
    if (device.update.in_progress) return say`Updating`;
    const other = this._sameFirmware(device);
    return other ? say`Can take the new firmware of ${this._name(other)}` : say`Firmware to install`;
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
      const name = this._name(device);
      this._fire("hass-notification", {
        message: device.awake
          ? say`${name} shows itself now`
          : say`${name} shows itself as soon as it is awake`,
      });
    } catch (error) {
      this._fire("hass-notification", { message: error.message });
    }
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
    const title =
      devices.length === 1
        ? say`Install new firmware on ${this._name(devices[0])}?`
        : say`Install new firmware on ${devices.length} devices?`;
    return html`
      <h2 id="dialog-title">${title}</h2>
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
            ? say`Same firmware as ${this._name(other)}: install it on ${found.length} more?`
            : say`Firmware to install on ${found.length} devices`}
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
        ? say`It starts after the update of ${this._name(first)}.`
        : say`It starts when the device next talks to the bridge.`;
      if (percent !== null) text = say`${percentText(percent)} sent. Keep the device powered, and don't move it.`;
      if (percent === 100) {
        text = say`The device has it and restarts with it.`;
        if (hasNoWayBack(device)) {
          text = this._now - Date.parse(device.last_seen) < BACK_AFTER
            ? say`The device has it and installs it now. Don't turn its power off.`
            : say`The device has not come back since it got the firmware. If it stays away, install firmware over USB.`;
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
    let text = say`It is signed for this device. The bridge sends it, and the device then restarts.`;
    if (other) {
      text = say`${this._name(other)} already has the new version, ${this._version(latest)}. The bridge sends it to this device too, which then restarts.`;
    }
    if (problem) text = say`The last try failed. ${sayBridge(problem)}. The device still runs ${this._version(device.update.installed)}.`;
    return html`<section class="card">
      <div class="heading">
        <h2 class="grow">
          ${other
            ? say`Same firmware as ${this._name(other)}: install it here too?`
            : say`Firmware to install: ${this._version(latest)}`}
        </h2>
        <button
          class="primary"
          ?disabled=${!bridge?.online}
          @click=${() => this._askFirst([device], () => this._install([device]))}
        >
          ${problem ? say`Try again` : say`Install`}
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
          ? say`Home Assistant needs the key of this device to send it new firmware from this page.`
          : say`Send new firmware to this device from here. That needs one last install over USB.`}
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
        <div class="heading">
          <h2 class="grow">Nothing was installed</h2>
          ${file && this._data.esphome_page
            ? this._renderESPHomeLink(file, say`Open in ESPHome`, "button")
            : nothing}
        </div>
        <p class="error" role="alert">${refused || this._errorText(error)}.</p>
      </section>`;
    }
    let text = say`Looking for the device in ESPHome.`;
    if (file) text = say`ESPHome builds ${file}. The first time takes several minutes.`;
    if (percent !== null) text = say`ESPHome builds ${file}: ${percentText(percent)}.`;
    if (sending) text = say`Checking the firmware from ${file} and handing it to the bridge.`;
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
      if (!event.dataTransfer.types.includes("Files")) return; // not translated
      event.preventDefault();
      this._dragging = Boolean(bridge?.online) && !busy;
      event.dataTransfer.dropEffect = this._dragging ? "copy" : "none";
    };
    const drop = (event) => {
      event.preventDefault();
      if (this._dragging) send(event.dataTransfer.files[0]);
      this._dragging = false;
    };
    const format = hasNoWayBack(device) ? "Standard" : "OTA"; // not translated, as ESPHome is in English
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
                ? html`<b>Changed in ESPHome.</b> Your latest changes aren't on this device yet.
                    ${version
                      ? html`It also gets espnow2mqtt ${version}. ${this._bridgeFirst([device])}
                          <a href="${DOCS}/changelog" target="_blank" rel="noreferrer">What's new</a>.`
                      : nothing}`
                : hasESPHome && device.not_in_esphome
                  ? html`ESPHome has no device with the product
                      <b>${device.update.product}</b>. If you build this one in the Arduino IDE or
                      PlatformIO, do that again and drop
                      <a href="${DOCS}/updates#arduino" target="_blank" rel="noreferrer">the file</a>
                      here. If you renamed it in ESPHome, set <b>product</b> to its old name there.`
                : hasESPHome && this._data.esphome_problem
                  ? html`<b>Can't see what has changed in ESPHome.</b> ${this._errorText(this._data.esphome_problem)}.`
                : hasESPHome
                  ? device.up_to_date && !this._newerVersion(device)
                    ? say`Up to date with ESPHome.`
                    : say`ESPHome builds the YAML of this device, and the bridge sends the new firmware. You can also choose a file, or drop it here.`
                  : html`In ESPHome, select <b>Install</b> and <b>Download firmware binary</b>,
                      and take the <b>${format} format</b>. Then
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
      if (response.status === 413) error = say`The file is too big for a device`;
      else if (!response.ok) error = this._errorText(await response.json());
    } catch {
      error = say`Home Assistant didn't answer. Try again`;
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
};
