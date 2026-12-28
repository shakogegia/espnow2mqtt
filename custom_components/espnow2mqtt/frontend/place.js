// The dialog that helps to find a good place for a device.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { html, nothing } from "./lit.js";
import { DOMAIN, PLACE_ANSWER_MS, PLACE_SILENT_MS, PLACE_READINGS, signal } from "./words.js";

export const Place = (Base) => class extends Base {
  // A good place for a device. The bridge measures for as long as this is open.

  _openPlace(mac) {
    this._now = Date.now();
    this._dialog = { kind: "place", mac, opened: this._now, readings: [] };
    const opened = this._closed;
    this._placing = this.hass.connection.subscribeMessage(
      (place) => this._closed === opened && this._receivePlace(place),
      { type: `${DOMAIN}/find_place`, mac },
    );
    this._placing.catch((error) => {
      if (this._closed === opened) this._dialog = { ...this._dialog, error: error.message };
    });
  }

  _stopPlace() {
    this._placing?.then((stop) => stop()).catch(() => {});
    this._placing = undefined;
  }

  _receivePlace({ heard, asked, answers }) {
    this._now = Date.now();
    const next = { ...this._dialog, asked, answers, works: true };
    if (heard) {
      next.heardAt = this._now;
      next.readings = [...next.readings, heard].slice(-PLACE_READINGS);
    }
    this._dialog = next;
  }

  _renderPlace({ mac, opened, works, readings, heardAt, asked, answers, error }) {
    const device = this._data.devices.find((d) => d.mac === mac);
    if (!device) return this._renderGone();
    const name = this._name(device);
    let content;
    if (error) content = html`<p class="error" role="alert">${error}</p>`;
    else if (readings.length) {
      content = this._renderReadings(device, readings, asked && `${answers} of ${asked}`);
    } else if (!works && this._now - opened > PLACE_ANSWER_MS) {
      content = this._renderAlert("warn", "The bridge doesn't answer. It may need newer firmware.");
    } else {
      content = html`<p class="hint center">
        ${device.awake ? "Waiting for the first answer" : "Waiting until it wakes"}
      </p>`;
    }
    const silent = this._now - (heardAt ?? opened);
    return html`
      <h2 id="dialog-title">Find a good place</h2>
      <p>
        ${device.awake
          ? `Take ${name} to another place, and wait a few seconds there. The bridge asks it about once a second.`
          : `${name} sleeps, so it sends something only when it wakes. At each place, press its button or its reset button.`}
      </p>
      ${content}
      ${device.awake && works && silent > PLACE_SILENT_MS
        ? this._renderAlert("warn", "It doesn't answer now. It may be out of range here.")
        : nothing}
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Done</button>
      </div>
    `;
  }

  _renderReadings(device, readings, answered) {
    const last = { ...device, ...readings.at(-1) };
    const rssi = this._rssi(last);
    const via = this._via(last);
    const strength = rssi === null ? undefined : signal(rssi);
    return html`
      <div class="reading ${strength?.tone ?? ""}">
        <strong>${strength?.word ?? "Not measured"}</strong>
        <span>${rssi === null ? nothing : `${rssi} dBm`}</span>
      </div>
      <div class="readings" role="img" aria-label="The last readings, the newest one on the right">
        ${readings.map((reading) => {
          const value = this._rssi({ ...device, ...reading });
          if (value === null) return html`<i></i>`;
          // From -95 to -45 dBm
          const height = Math.min(100, Math.max(6, (value + 95) * 2));
          return html`<i class=${signal(value).tone} style="height: ${height}%"></i>`;
        })}
      </div>
      <dl class="facts few">
        <div><dt>Connected through</dt><dd>${this._viaText(last) ?? "Bridge"}</dd></div>
        ${answered ? html`<div><dt>Last answers</dt><dd>${answered}</dd></div>` : nothing}
      </dl>
      <p class="hint">
        ${via && rssi === null
          ? this._whyNoSignal(last, "this device")
          : html`Good or Excellent is what you want. Each bar is a reading, and a higher one is
            better${via ? html`. This is how well ${via} hears it` : nothing}.`}
      </p>
    `;
  }
};
