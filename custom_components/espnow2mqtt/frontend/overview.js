// The top of the first page: what was found, what is wrong and what needs a look.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import { HOME, DOCS, icon, USB_PROBLEMS, SETTINGS } from "./words.js";
import { say, sayMarked } from "./language.js";

export const Overview = (Base) => class extends Base {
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
        <h2 class="grow">${names.length > 1 ? say`New bridges on your network` : say`New bridge on your network`}</h2>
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
    return html`${sayMarked(USB_PROBLEMS[state])}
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
        say`No bridge yet`,
        say`A bridge is a small board that connects your ESP-NOW devices to Home Assistant. You can install it from your browser. When it runs, it shows up here.`,
        html`<a class="button primary" href="${DOCS}/bridges" target="_blank" rel="noreferrer">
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
};
