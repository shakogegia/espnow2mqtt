// What a device asked to do in Home Assistant, and what it may do.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { html, nothing } from "./lit.js";
import { EVENT_CALL, icon } from "./words.js";

export const Permissions = (Base) => class extends Base {
  // What devices may do

  _renderEntityName(id) {
    const name = this.hass.states[id]?.attributes.friendly_name;
    return name ? html`<b>${name}</b> <small>${id}</small>` : html`<b>${id}</b>`;
  }

  _renderRequest([kind, name, rest]) {
    if (kind === "state") {
      return html`read ${rest ? html`<b>${rest}</b> of ` : nothing}${this._renderEntityName(name)}`;
    }
    if (name === EVENT_CALL) return html`fire the event <b>${rest}</b>`;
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
};
