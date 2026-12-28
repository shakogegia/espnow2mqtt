// "Only if" of direct control: what has to be true when something starts it.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { html, nothing } from "./lit.js";
import { ONLY_IF_VERSION, capital, splitOnlyIf, withUnit } from "./words.js";

const KINDS = {
  always: "Always",
  dark: "It is dark",
  time: "At certain times",
  state: "Something is on or off",
  value: "A value is…",
};
const DARK = 40; // lx, about what a room has in the evening without a lamp
const NIGHT = { start: "22:00", stop: "06:00" };

const minutes = (time) => Number(time.slice(0, 2)) * 60 + Number(time.slice(3));

export const OnlyIf = (Base) => class extends Base {
  // What a condition looks at, and how to say it. own is the device of this page
  _onlyIf(text, own) {
    const only = splitOnlyIf(text);
    if (!only) return undefined;
    if (only.kind === "time") {
      const between = `between ${this._clock(only.start)} and ${this._clock(only.stop)}`;
      return { ...only, says: `it is ${between}`, wasNot: `it was not ${between}` };
    }
    const device = this._data.devices.find((d) => d.mac === only.mac);
    const entity = device?.entities.find((e) => e.key === only.key);
    const name = this._entityName(only.mac, only.key, own);
    const how =
      only.kind === "state"
        ? this._onOrOff(entity, only.is)
        : `${only.side} ${withUnit(only.limit, entity?.unit)}`;
    return { ...only, device, entity, says: `${name} is ${how}`, wasNot: `${name} was not ${how}` };
  }

  // A light is on. A contact is open, as Home Assistant calls it
  _onOrOff(entity, is) {
    return entity?.platform === "binary_sensor" ? this._stateName(entity, is) : is;
  }

  // If it is true now, as far as Home Assistant knows
  _isTrueNow(only) {
    if (only.kind === "time") {
      const now = minutes(this._timeNow());
      const [start, stop] = [minutes(only.start), minutes(only.stop)];
      return start < stop ? now >= start && now < stop : now >= start || now < stop;
    }
    const state = this.hass.states[only.entity?.entity_id];
    if (!state || ["unknown", "unavailable"].includes(state.state)) return undefined;
    if (only.kind === "state") return state.state === only.is;
    // The user can have another unit than the device
    if ((state.attributes.unit_of_measurement ?? "") !== (only.entity.unit ?? "")) return undefined;
    const value = Number(state.state);
    if (Number.isNaN(value) || Number.isNaN(only.limit)) return undefined;
    return only.side === "above" ? value > only.limit : value < only.limit;
  }

  // At home, which can be somewhere else than this browser
  _timeNow() {
    return new Date(this._now).toLocaleTimeString("en-GB", {
      hour: "2-digit", minute: "2-digit", timeZone: this.hass.config?.time_zone,
    });
  }

  // As the user wants it in Home Assistant, such as 10:00 PM for 22:00
  _clock(time) {
    const { language, time_format: format } = this.hass.locale ?? {};
    const options = { hour: "numeric", minute: "2-digit" };
    if (format === "12" || format === "24") options.hourCycle = format === "12" ? "h12" : "h23";
    const [hour, minute] = time.split(":").map(Number);
    return new Date(2000, 0, 1, hour, minute).toLocaleTimeString(format === "system" ? undefined : language, options);
  }

  // What the dialog offers, and what is chosen. A bridge with older firmware can't do it.
  _onlyIfChoice(dialog, devices, trigger, version) {
    const things = devices.flatMap((device) =>
      device.entities
        .filter((e) => e.check && !(device === trigger.device && e.key === trigger.key))
        .map((entity) => ({ device, entity, name: entity.name, id: `${device.mac} ${entity.key}` })),
    );
    const values = things.filter((t) => t.entity.check === "value");
    const lists = {
      dark: values.filter((t) => t.entity.device_class === "illuminance"),
      state: things.filter((t) => t.entity.check === "state"),
      value: values,
    };
    const kinds = Object.keys(KINDS).filter((k) => !lists[k] || lists[k].length);
    const kind = kinds.includes(dialog.check) ? dialog.check : "always";
    const thing = lists[kind]?.find((t) => t.id === dialog.checkOf) ?? lists[kind]?.[0];
    const { is = "on", start = NIGHT.start, stop = NIGHT.stop } = dialog;
    const side = kind === "dark" ? "below" : (dialog.side ?? "above");
    const limit = kind === "dark" && !("limit" in dialog) ? DARK : dialog.limit;
    const text = {
      always: "",
      dark: `${thing?.id} below ${limit}`,
      time: `time ${start} ${stop}`,
      state: `${thing?.id} ${is}`,
      value: `${thing?.id} ${side} ${limit}`,
    }[kind];
    const isOffered = version >= ONLY_IF_VERSION || Boolean(dialog.check);
    return { isOffered, kinds, kind, list: lists[kind], thing, is, start, stop, side, limit, text };
  }

  _renderOnlyIf(choice, { choose, ask, chips, change, named, busy }) {
    if (!choice.isOffered) return nothing;
    const { kinds, kind, list, thing, is, start, stop, side, limit, text } = choice;
    const unit = thing?.entity.unit ? ` (${thing.entity.unit})` : "";
    const pickKind = (k) => {
      // The limit of one sensor means nothing for another
      const { limit: _, ...rest } = this._dialog;
      this._dialog = rest;
      return { check: k, checkOf: undefined };
    };
    const askTime = (label, value, pick) => html`<label class="field">
      <span>${label}</span>
      <input
        type="time"
        required
        .value=${value}
        ?disabled=${busy}
        @change=${(e) => e.target.value && change(pick(e.target.value))}
      />
    </label>`;
    const what = () =>
      choose("Look at", list, thing, named, (t) => ({
        checkOf: t.id,
        ...(t.entity.unit === thing.entity.unit ? {} : { limit: undefined }),
      }));
    return html`${chips("Only if", "link-only-if", kinds, kind, (k) => KINDS[k], pickKind)}
      ${list ? what() : nothing}
      ${kind === "dark" ? ask(`Below${unit}`, limit, {}, (n) => ({ limit: n })) : nothing}
      ${kind === "state"
        ? choose("It is", ["on", "off"], is, (s) => capital(this._onOrOff(thing.entity, s)), (s) => ({ is: s }))
        : nothing}
      ${kind === "value"
        ? html`<div class="pair">
            ${choose("It is", ["above", "below"], side, capital, (s) => ({ side: s }))}
            ${ask(`Limit${unit}`, limit, {}, (n) => ({ limit: n }))}
          </div>`
        : nothing}
      ${kind === "time"
        ? html`<div class="pair">
            ${askTime("From", start, (t) => ({ start: t }))} ${askTime("Until", stop, (t) => ({ stop: t }))}
          </div>`
        : nothing}
      ${kind === "always" ? nothing : html`<p class="hint">${this._onlyIfHint(text, thing)}</p>`}`;
  }

  // How it is now, and what that means
  _onlyIfHint(text, thing) {
    const only = this._onlyIf(text);
    const isTrue = only && this._isTrueNow(only);
    const means = { true: ", so this would happen.", false: ", so nothing would happen." }[isTrue] ?? ".";
    if (!thing) {
      return `It is ${this._clock(this._timeNow())} now${means} The bridge has the time from Home Assistant and keeps it while that is off. After a power cut, this happens at any time until Home Assistant is back.`;
    }
    if (this._isQuiet(thing.device)) {
      return `${this._name(thing.device)} is silent. Until it is back, this happens in any case.`;
    }
    const now = this._stateNow(thing.entity);
    return now ? `${now}${means}` : "It has no value now. Until it has one, this happens in any case.";
  }
};
