// The dialog that helps to find a good place for a device.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { html, nothing } from "./lit.js";
import {
  DIRECT, DOMAIN, PLACE_ANSWER_MS, PLACE_SILENT_MS, PLACE_READINGS, PLACE_TWICE_SINCE, PLACE_FAST_SINCE, PLACE_WAYS_SINCE, isNewer, signal, answering,
} from "./words.js";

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
    this._dialog = { kind: "place", mac, opened: this._now, pace: 2, readings: [] };
    this._askPlace();
  }

  _askPlace() {
    this._stopAsking();
    const { mac, pace, way } = this._dialog;
    // The one before can still hear the first answers to this one
    const placing = this.hass.connection.subscribeMessage(
      (place) => this._placing === placing && this._receivePlace(place),
      { type: `${DOMAIN}/find_place`, mac, per_second: pace, ...(way === undefined ? {} : { way: way || "auto" }) },
    );
    this._placing = placing;
    placing.catch((error) => {
      if (this._placing === placing) this._dialog = { ...this._dialog, error: error.message };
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

  _receivePlace({ heard, asked, answers, per_second, fastest, can_try }) {
    this._now = Date.now();
    const known = { works: true, perSecond: per_second, canBeFast: fastest >= 4, canTry: can_try };
    const next = { ...this._dialog, asked, answers, ...known };
    if (heard) {
      this._beep({ ...heard, asked, answers });
      next.heardAt = this._now;
      next.readings = [...next.readings, { ...heard, asked, answers }].slice(-PLACE_READINGS);
    }
    this._dialog = next;
  }

  // A phone allows sound only after a tap, so this starts with the one on the switch

  _setSound(on) {
    this._audio?.close().catch(() => {});
    this._audio = on ? new AudioContext() : undefined;
    this._beeped = undefined;
  }

  // Such as behind an ESP8266, which can't measure how well it hears a device
  _showsAnswers(device, reading) {
    return reading.asked > 0 && this._rssi({ ...device, ...reading }) === null;
  }

  // From 0 to 1
  _quality(device, reading, showsAnswers) {
    if (showsAnswers) return reading.asked ? reading.answers / reading.asked : 0;
    const rssi = this._rssi({ ...device, ...reading }) ?? WEAKEST;
    return Math.min(1, Math.max(0, (rssi - WEAKEST) / (BEST - WEAKEST)));
  }

  // The better it is, the higher it sounds, so nobody has to look at the page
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
    const quality = this._quality(device, heard, this._showsAnswers(device, heard));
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
    const showsAnswers = readings.length > 0 && this._showsAnswers(device, readings.at(-1));
    let content;
    if (error) content = html`<p class="error" role="alert">${error}</p>`;
    else if (readings.length) {
      content = this._renderReadings(device, { readings, asked, answers }, showsAnswers);
    } else if (!works && this._now - opened > PLACE_ANSWER_MS) {
      content = this._renderAlert("warn", "The bridge doesn't answer. It may need newer firmware.");
    } else {
      content = html`<p class="hint center">
        ${device.awake ? "Waiting for the first answer" : "Waiting until it wakes"}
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
          ? `Take ${name} to another place, and wait a few seconds there.`
          : `${name} sleeps, so it sends something only when it wakes. At each place, press its button or its reset button.`}
      </p>
      ${content}
      ${device.awake && works && silent > PLACE_SILENT_MS
        ? this._renderAlert("warn", this._whySilent(device, dialog))
        : nothing}
      ${works ? this._renderPlaceWay(device, dialog) : nothing}
      ${device.awake && perSecond ? this._renderPlaceSpeed(device, dialog) : nothing}
      ${works
        ? html`<label class="setting">
            <span>
              Sound
              <span class="secondary">
                A beep for each answer. It gets higher
                ${showsAnswers ? "when more checks are answered" : "with a better signal"}.
              </span>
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
    if (!way) return "It doesn't answer now. It may be out of range here.";
    if (way === DIRECT) return "It doesn't reach the bridge without a relay here.";
    const relay = this._data.devices.find((d) => d.mac === way);
    return `It doesn't reach the bridge through ${relay ? this._name(relay) : "that relay"} here.`;
  }

  // Only to compare them. What the user saved for the device stays.
  _renderPlaceWay(device, { canTry, way = device.connection ?? "" }) {
    if (!this._canChooseConnection(device)) return nothing;
    if (!canTry) {
      return html`<p class="hint">
        To try a connection here, the bridge needs espnow2mqtt ${PLACE_WAYS_SINCE} or later.
      </p>`;
    }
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

  _renderPlaceSpeed(device, { pace, canBeFast }) {
    // Without its version, it may be able to
    const isOlder = (version) => Boolean(device.library) && isNewer(version, device.library);
    const isOld = isOlder(PLACE_TWICE_SINCE);
    const isSlow = !canBeFast || isOlder(PLACE_FAST_SINCE);
    const choose = (event) => {
      this._dialog = { ...this._dialog, pace: Number(event.target.value) };
      this._askPlace();
    };
    const speeds = [
      [4, "Four times a second", isSlow],
      [2, "Twice a second", isOld],
      [1, "Once a second", false],
    ];
    let hint;
    if (isOld) {
      hint = `To answer twice a second, the device needs espnow2mqtt ${PLACE_TWICE_SINCE} or later.`;
    } else if (isSlow) {
      hint = `For four times a second, the bridge and the device need espnow2mqtt ${PLACE_FAST_SINCE} or later.`;
    }
    return html`<label class="field">
        <span>Check the signal</span>
        <select ?disabled=${isOld} @change=${choose}>
          ${speeds.map(
            ([value, text, tooFast]) => html`<option
              value=${value}
              ?disabled=${tooFast}
              .selected=${value === (isOld ? 1 : pace)}
            >
              ${text}
            </option>`,
          )}
        </select>
      </label>
      ${hint ? html`<p class="hint">${hint}</p>` : nothing}`;
  }

  _renderReadings(device, { readings, asked, answers }, showsAnswers) {
    const last = { ...device, ...readings.at(-1) };
    const rssi = this._rssi(last);
    const via = this._via(last);
    const checks = asked < 10 ? asked : "the last 10";
    let judged = { word: this._noSignal(last), tone: "" };
    if (showsAnswers) judged = answering(answers / asked);
    else if (rssi !== null) judged = signal(rssi);
    let detail = rssi === null ? "" : `${rssi} dBm`;
    if (showsAnswers) detail = `${answers} of ${asked} checks`;
    const bar = (reading) => {
      const value = this._rssi({ ...device, ...reading });
      if (showsAnswers ? !reading.asked : value === null) return html`<i></i>`;
      const quality = this._quality(device, reading, showsAnswers);
      const { tone } = showsAnswers ? answering(quality) : signal(value);
      return html`<i class=${tone} style="height: ${Math.max(6, quality * 100)}%"></i>`;
    };
    const advice = html`Good or Excellent is what you want. Each bar is a reading, and a higher one is
      better${via ? html`. This is how well ${via} hears it` : nothing}.`;
    return html`
      <div class="reading ${judged.tone}">
        <strong>${judged.word}</strong>
        <span>${detail || nothing}</span>
      </div>
      <div class="readings" role="img" aria-label="The last readings, the newest one on the right">
        ${readings.map(bar)}
      </div>
      <dl class="facts few">
        <div><dt>Connected through</dt><dd>${this._viaText(last) ?? "Bridge"}</dd></div>
        ${asked ? html`<div><dt>Answered</dt><dd>${answers} of ${checks} checks</dd></div>` : nothing}
      </dl>
      <p class="hint">
        ${via && rssi === null ? this._whyNoSignal(last, "this device") : advice}
        ${showsAnswers
          ? "So each bar shows how many of the last 10 checks were answered. Good is what you want."
          : nothing}
      </p>
    `;
  }
};
