// The dialog that helps to find a good place for a device.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import {
  DIRECT, DOMAIN, PLACE_ANSWER_MS, PLACE_SILENT_MS, PLACE_READINGS, PLACE_TWICE_SINCE, isNewer, signal,
} from "./words.js";
import { say } from "./language.js";

// From the weakest signal to the best one, in dBm and in Hz
const WEAKEST = -95;
const BEST = -45;
const LOWEST = 300;
const HIGHEST = 1500;
const BEEP_SECONDS = 0.12;

export const Place = (Base) => class extends Base {
  // A good place for a device. The bridge measures for as long as this is open.

  _openPlace(mac) {
    this._now = Date.now();
    this._dialog = { kind: "place", mac, opened: this._now, readings: [] };
    this._askPlace();
  }

  _askPlace() {
    this._stopAsking();
    const { mac, slow = false, way } = this._dialog;
    // The one before can still hear the first answers to this one
    const placing = this.hass.connection.subscribeMessage(
      (place) => this._placing === placing && this._receivePlace(place),
      { type: `${DOMAIN}/find_place`, mac, slow, ...(way === undefined ? {} : { way: way || "auto" }) },
    );
    this._placing = placing;
    placing.catch((error) => {
      if (this._placing === placing) this._dialog = { ...this._dialog, error: this._errorText(error) };
    });
  }

  _stopAsking() {
    this._placing?.then((stop) => stop()).catch(() => {});
    this._placing = undefined;
  }

  _stopPlace() {
    this._stopAsking();
    this._setSound(false);
  }

  _receivePlace({ heard, asked, answers, per_second, can_try }) {
    this._now = Date.now();
    const next = { ...this._dialog, asked, answers, works: true, perSecond: per_second, canTry: can_try };
    if (heard) {
      this._beep(heard);
      next.heardAt = this._now;
      next.readings = [...next.readings, heard].slice(-PLACE_READINGS);
    }
    this._dialog = next;
  }

  // A phone allows sound only after a tap, so this starts with the one on the switch

  _setSound(on) {
    this._audio?.close().catch(() => {});
    this._audio = on ? new AudioContext() : undefined;
    this._beeped = undefined;
  }

  // The better the signal, the higher it sounds, so nobody has to look at the page
  _beep(heard) {
    const audio = this._audio;
    if (!audio) return;
    if (audio.state !== "running") {
      // Such as after a phone call. Until then its time stands still, and beeps would pile up.
      audio.resume().catch(() => {});
      return;
    }
    const start = audio.currentTime;
    if (start - this._beeped < BEEP_SECONDS) return; // one packet can bring two messages
    this._beeped = start;
    const device = this._data.devices.find((d) => d.mac === this._dialog.mac);
    const rssi = this._rssi({ ...device, ...heard }) ?? WEAKEST;
    const quality = Math.min(1, Math.max(0, (rssi - WEAKEST) / (BEST - WEAKEST)));
    const tone = audio.createOscillator();
    const volume = audio.createGain();
    tone.frequency.value = LOWEST * (HIGHEST / LOWEST) ** quality;
    volume.gain.setValueAtTime(0.4, start);
    volume.gain.exponentialRampToValueAtTime(0.001, start + BEEP_SECONDS);
    tone.connect(volume).connect(audio.destination);
    tone.start(start);
    tone.stop(start + BEEP_SECONDS);
  }

  _renderPlace(dialog) {
    const { mac, opened, works, perSecond, readings, heardAt, asked, answers, error } = dialog;
    const device = this._data.devices.find((d) => d.mac === mac);
    if (!device) return this._renderGone();
    const name = this._name(device);
    let content;
    if (error) content = html`<p class="error" role="alert">${error}</p>`;
    else if (readings.length) {
      content = this._renderReadings(device, readings, asked && say`${answers} of ${asked}`);
    } else if (!works && this._now - opened > PLACE_ANSWER_MS) {
      content = this._renderAlert("warn", say`The bridge doesn't answer. It may need newer firmware.`);
    } else {
      content = html`<p class="hint center">
        ${device.awake ? say`Waiting for the first answer` : say`Waiting until it wakes`}
        ${!device.awake && dialog.way
          ? html`<br />If you just woke it, it doesn't reach the bridge this way.`
          : nothing}
      </p>`;
    }
    const silent = this._now - (heardAt ?? opened);
    return html`
      <h2 id="dialog-title">Find a good place</h2>
      <p>
        ${device.awake
          ? say`Take ${name} to another place, and wait a few seconds there.`
          : say`${name} sleeps, so it sends something only when it wakes. At each place, press its button or its reset button.`}
      </p>
      ${content}
      ${device.awake && works && silent > PLACE_SILENT_MS
        ? this._renderAlert("warn", this._whySilent(device, dialog))
        : nothing}
      ${this._renderPlaceWay(device, dialog)}
      ${device.awake && perSecond ? this._renderPlaceSpeed(device, dialog) : nothing}
      ${works
        ? html`<label class="setting">
            <span>
              Sound
              <span class="secondary">A beep for each answer. It gets higher with a better signal.</span>
            </span>
            <input
              type="checkbox"
              role="switch"
              class="switch"
              @change=${(event) => this._setSound(event.target.checked)}
            />
          </label>`
        : nothing}
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Done</button>
      </div>
    `;
  }

  _whySilent(device, { way }) {
    if (!way) return say`It doesn't answer now. It may be out of range here.`;
    if (way === DIRECT) return say`It doesn't reach the bridge without a relay here.`;
    const relay = this._data.devices.find((d) => d.mac === way);
    return relay
      ? say`It doesn't reach the bridge through ${this._name(relay)} here.`
      : say`It doesn't reach the bridge through that relay here.`;
  }

  // Only to compare them. What the user saved for the device stays.
  _renderPlaceWay(device, { canTry, way = device.connection ?? "" }) {
    if (!canTry || !this._canChooseConnection(device)) return nothing;
    const choose = (event) => {
      // The readings of another way would only confuse
      const fresh = { readings: [], heardAt: undefined, opened: Date.now(), asked: 0 };
      this._dialog = { ...this._dialog, ...fresh, way: event.target.value };
      this._askPlace();
    };
    return html`<label class="field">
        <span>Try a connection</span>
        <select @change=${choose}>
          ${this._waysFor(device).map(
            ([value, text]) => html`<option value=${value} .selected=${value === way}>${text}</option>`,
          )}
        </select>
      </label>
      <p class="hint">Only for this test. Nothing is saved.</p>`;
  }

  _renderPlaceSpeed(device, { slow }) {
    // Without its version, it may be able to
    const isOld = Boolean(device.library) && isNewer(PLACE_TWICE_SINCE, device.library);
    const choose = (event) => {
      const once = event.target.value === "1";
      this._dialog = { ...this._dialog, slow: once };
      this._askPlace();
    };
    return html`<label class="field">
        <span>Check the signal</span>
        <select ?disabled=${isOld} @change=${choose}>
          <option value="2" .selected=${!isOld && !slow}>Twice a second</option>
          <option value="1" .selected=${isOld || slow}>Once a second</option>
        </select>
      </label>
      ${isOld
        ? html`<p class="hint">
            To answer twice a second, the device needs espnow2mqtt ${PLACE_TWICE_SINCE} or later.
          </p>`
        : nothing}`;
  }

  _renderReadings(device, readings, answered) {
    const last = { ...device, ...readings.at(-1) };
    const rssi = this._rssi(last);
    const via = this._via(last);
    const strength = rssi === null ? undefined : signal(rssi);
    return html`
      <div class="reading ${strength?.tone ?? ""}">
        <strong>${strength?.word ?? say`Not measured`}</strong>
        <span>${rssi === null ? nothing : `${rssi} dBm`}</span>
      </div>
      <div class="readings" role="img" aria-label="The last readings, the newest one on the right">
        ${readings.map((reading) => {
          const value = this._rssi({ ...device, ...reading });
          if (value === null) return html`<i></i>`;
          const height = Math.min(100, Math.max(6, ((value - WEAKEST) / (BEST - WEAKEST)) * 100));
          return html`<i class=${signal(value).tone} style="height: ${height}%"></i>`;
        })}
      </div>
      <dl class="facts few">
        <div><dt>Connected through</dt><dd>${this._viaText(last) ?? say`Bridge`}</dd></div>
        ${answered ? html`<div><dt>Last answers</dt><dd>${answered}</dd></div>` : nothing}
      </dl>
      <p class="hint">
        ${via && rssi === null
          ? this._whyNoSignal(last)
          : html`Good or Excellent is what you want. Each bar is a reading, and a higher one is
            better. ${via ? say`This is how well ${via} hears it.` : nothing}`}
      </p>
    `;
  }
};
