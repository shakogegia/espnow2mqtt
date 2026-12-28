// The ESP-NOW page. Home Assistant loads this file as it is, there is no build step.
// It gets its data from websocket.py and takes colors and sizes from Home Assistant's theme.
// Each part of the page has a file of its own, and this one puts them together.

import { LitElement, nothing } from "./lit.js";
import { html } from "./html.js";
import { styles } from "./styles.js";
import { DOMAIN, HOME, DOCS, MQTT_SETTINGS, icon, changes } from "./words.js";
import { languageFor, loadLanguage, setTexts, say } from "./language.js";
import { sayBridge } from "./bridge-texts.js";
import { Status } from "./status.js";
import { Firmware } from "./firmware.js";
import { Bridge } from "./bridge.js";
import { Overview } from "./overview.js";
import { Devices } from "./devices.js";
import { Permissions } from "./permissions.js";
import { DirectControl } from "./direct-control.js";
import { Device } from "./device.js";
import { Activity } from "./activity.js";
import { Place } from "./place.js";
import { Move } from "./move.js";
import { Pairing } from "./pairing.js";
import { RenameAndReplace } from "./rename-and-replace.js";
import { BridgeSettings } from "./bridge-settings.js";

// Each part adds its methods to the class before it
const PARTS = [
  Status, Firmware, Bridge, Overview, Devices, Permissions, DirectControl, Device, Activity, Place, Move,
  Pairing, RenameAndReplace, BridgeSettings,
];

class Espnow2MqttPanel extends PARTS.reduce((base, part) => part(base), LitElement) {
  static properties = {
    hass: { attribute: false },
    narrow: { type: Boolean },
    route: { attribute: false },
    panel: { attribute: false },
    _data: { state: true },
    _error: { state: true },
    _language: { state: true },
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
    if (changed.has("hass") && this.isConnected) {
      this._subscribe();
      this._loadLanguage();
    }
    const from = changed.get("route")?.path;
    // Before the new page is there, because a shorter one moves the window by itself
    if (from !== undefined && this._macIn(from) === undefined) this._listAt = window.scrollY;
  }

  updated(changed) {
    const dialog = this.renderRoot.querySelector("dialog");
    if (dialog && !dialog.open) {
      this._opener = this.renderRoot.activeElement;
      dialog.showModal();
    }
    const title = this.renderRoot.querySelector("h1");
    const lostFocus = [null, title].includes(this.renderRoot.activeElement);
    if (changed.get("_dialog") && !this._dialog && lostFocus) this._opener?.focus({ preventScroll: true });
    // Home Assistant leaves the window where it was
    const from = changed.get("route")?.path;
    const mac = this._macIn(this.route?.path);
    if (from !== undefined && this._macIn(from) !== mac) {
      window.scrollTo(0, mac === undefined ? (this._listAt ?? 0) : 0);
      this._follows = undefined;
      // Someone who uses the keyboard goes on from the new page, or from the device that was open
      const row = `.devices a[href="${HOME}/device/${this._macIn(from)}"]`;
      const next = (mac === undefined && this.renderRoot.querySelector(row)) || title;
      if (lostFocus) next?.focus({ preventScroll: true });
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
      this._error = this._errorText(error);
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
    if (this._dialog?.kind === "link") this._dialog = { ...this._dialog, shown: this._shownLink };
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

  async _call(type, message = {}) {
    try {
      return await this.hass.callWS({ type: `${DOMAIN}/${type}`, ...message });
    } catch (error) {
      throw new Error(this._errorText(error));
    }
  }

  // The texts of the page, and those of the integration's errors
  async _loadLanguage() {
    const code = languageFor(this.hass.language);
    if (code === this._asked) return;
    this._asked = code;
    const errors =
      code === "en" ? undefined : this.hass.loadBackendTranslation("exceptions", DOMAIN).catch(() => undefined);
    const [texts, localize] = await Promise.all([loadLanguage(code), errors]);
    if (this._asked !== code) return;
    setTexts(code, texts);
    this._localizeError = localize;
    this._language = code;
  }

  // An error of the integration, which has its English text and the key of its translation
  _errorText(error) {
    if (typeof error === "string") return error;
    const { message, translation_key: key, translation_placeholders: values } = error;
    if (!key || !this._localizeError) return message;
    const own = Object.entries(values ?? {}).map(([name, value]) => [name, sayBridge(String(value))]);
    const text = this._localizeError(
      `component.${DOMAIN}.exceptions.${key}.message`,
      Object.fromEntries(own),
    );
    return text || message;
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
    if (!this.hass || !this._language) return nothing;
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
      <h1 tabindex="-1">${mac ? (device ? this._name(device) : say`Device`) : "ESP-NOW"}</h1>
      <a class="icon" href=${DOCS} target="_blank" rel="noreferrer" aria-label="Help">
        ${icon("help-circle-outline")}
      </a>
    </header>`;
  }

  _renderBody(mac, device) {
    const data = this._data;
    if (this._error) return this._renderNotice("alert-circle-outline", say`The page can't load`, this._error);
    if (!data) return html`<div class="loading" role="status">Loading</div>`;
    if (!data.loaded) {
      return this._renderNotice(
        "alert-circle-outline",
        say`ESP-NOW is not running`,
        say`Check the ESP-NOW integration under Settings, Devices & services.`,
      );
    }
    if (mac && !device) {
      return this._renderNotice(
        "help-network-outline",
        say`This device is not paired`,
        say`It was forgotten, or it has another address.`,
        html`<button class="primary" @click=${() => this._go(HOME)}>Show all devices</button>`,
      );
    }
    return html`
      ${data.mqtt_connected
        ? nothing
        : this._renderNoBroker()}
      ${data.finds_devices ? nothing : this._renderNoDiscovery()}
      ${device ? this._renderDevice(device) : this._renderOverview(data)}
    `;
  }

  _renderNoBroker() {
    return this._renderAlert(
      "bad",
      html`Home Assistant is not connected to the MQTT broker, so nothing new arrives. Check if the
        broker runs, and if its address and login are right in
        <a href=${MQTT_SETTINGS} @click=${(event) => this._link(event, MQTT_SETTINGS)}>the MQTT integration</a>. Until
        then, this page shows what it knew last.`,
    );
  }

  _renderNoDiscovery() {
    return this._renderAlert(
      "bad",
      html`Devices get no entities, because Home Assistant doesn't look for them. In the options of
        <a href=${MQTT_SETTINGS} @click=${(event) => this._link(event, MQTT_SETTINGS)}>the MQTT integration</a>, turn on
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

  _renderIconButton(symbol, text, action, disabled = false) {
    return html`<button
      class="icon"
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
      ${icon("home-assistant")}
    </a>`;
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
      settings: () => this._renderSettings(dialog),
      "device-settings": () => this._renderDeviceSettings(dialog),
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
      "long-range": () => this._renderLongRange(dialog),
      wifi: () => this._renderWifi(dialog),
      channel: () => this._renderChannel(dialog),
      connection: () => this._renderConnection(dialog),
      move: () => this._renderMove(dialog),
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

  _renderGone() {
    return html`
      <h2 id="dialog-title">Done</h2>
      <p>It is no longer in Home Assistant.</p>
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Close</button>
      </div>
    `;
  }

  static styles = styles;
}

customElements.define("espnow2mqtt-panel", Espnow2MqttPanel);
