// Direct control: what a bridge does by itself when a device says something.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import {
  DOCS, LINK_ROWS, icon, number, duration, ago, macWithColons, COMMANDS, ONE_BUTTON_VERSION,
  RESULTS_VERSION, linkFailure, resultRank, isLinkFailure, plainLink, DIMMING, LINK_DELAYS, MAX_LINK_DELAY, LINK_UNITS,
  PRESENCE, linkDelay, percentText, withUnit, ownDelay, toKelvin, splitCommand, joinCommand, splitLimits, usualEnd,
} from "./words.js";
import { say, sayMarked, listParts } from "./language.js";

export const DirectControl = (Base) => class extends Base {
  // What a device controls without Home Assistant

  // Of the device of this page only what it is, and of another one also its name
  _entityName(mac, key, own) {
    const device = this._data.devices.find((d) => d.mac === mac);
    if (!device) return macWithColons(mac);
    const name = device.entities.find((e) => e.key === key)?.name ?? key;
    return device === own ? name : `${this._name(device)}: ${name}`;
  }

  // What can start a link: each event, both states of a binary sensor, and a value that
  // goes above or below a limit
  _triggers(device) {
    const version = this._bridge(device.bridge)?.health.links_version ?? 1;
    return device.entities.flatMap((e) => {
      const from = {
        device, key: e.key, kind: e.trigger, unit: e.unit, deviceClass: e.device_class, entity: e,
      };
      if (e.trigger === "event") {
        return e.event_types.map((when) => ({ ...from, when, name: `${e.name}: ${when}` }));
      }
      if (version < 2) return [];
      if (e.trigger === "state") {
        return ["on", "off"].map((when) => ({
          ...from,
          when,
          name: `${e.name}: ${this._stateName(e, when)}`,
        }));
      }
      if (e.trigger === "value") {
        return [
          { ...from, when: "above", name: say`${e.name} goes above` },
          { ...from, when: "below", name: say`${e.name} goes below` },
        ];
      }
      return [];
    });
  }

  // As Home Assistant calls it, such as Detected for a motion sensor
  _stateName(entity, state) {
    const of = (kind) =>
      this.hass.localize?.(`component.binary_sensor.entity_component.${kind}.state.${state}`);
    return (of(entity?.device_class ?? "_") || of("_") || state).toLowerCase();
  }

  // How a sensor is now, and when a button last did this. So you see if a limit is near.
  _stateNow(entity, when) {
    const state = this.hass.states[entity?.entity_id];
    if (!state || ["unknown", "unavailable"].includes(state.state)) return "";
    if (entity.trigger === "event") {
      if (state.attributes.event_type !== when) return "";
      return say`Last time ${ago(state.state, this._now).toLowerCase()}`;
    }
    const now = this.hass.formatEntityState(state);
    return say`Now ${now.charAt(0).toLowerCase() + now.slice(1)}`; // but not the C of °C
  }

  _renderStateIcon(entity, other) {
    const state = this.hass.states[entity?.entity_id];
    return state
      ? html`<ha-state-icon .hass=${this.hass} .stateObj=${state}></ha-state-icon>`
      : icon(other);
  }

  _controls(device) {
    return device.entities
      .filter((e) => e.commands?.length)
      .map((e) => ({
        device,
        key: e.key,
        commands: [...e.commands, ...(e.values?.position ? ["POSITION"] : [])],
        values: e.values ?? {},
        name: e.name,
        entity: e,
      }));
  }

  _onSameBridge(device) {
    return this._byName(
      this._data.devices.filter((d) => d !== device && d.bridge === device.bridge),
    );
  }

  // What is added paused stays in Home Assistant, and the bridge doesn't do it for now
  _changeLinks(bridge, remove, add, paused = false) {
    return this._call("change_links", {
      bridge: bridge.name,
      remove: remove.map(plainLink),
      add: add.map(plainLink),
      paused: Boolean(paused),
    });
  }

  // The bridge does it now, as if the button was pressed. So nobody has to walk there, or
  // wait for a sensor.
  async _tryLinks(bridge, links) {
    const id = JSON.stringify(links.map(plainLink));
    this._trying = id;
    let message;
    try {
      const { results } = await this._call("try_links", {
        bridge: bridge.name,
        links: links.map(plainLink),
      });
      message = this._tryMessage(links, results);
    } catch (error) {
      message = error.message;
    }
    if (this._trying === id) this._trying = undefined;
    this._fire("hass-notification", { message });
  }

  _tryMessage(links, results) {
    const at = results.reduce((worst, r, i) => (resultRank(r) < resultRank(results[worst]) ? i : worst), 0);
    const [link, result] = [links[at], results[at]];
    if (result === "no_answer") return say`The bridge did not answer. Check that it is online.`;
    if (result === "unknown") {
      return say`The bridge doesn't do this by itself yet. Wait a moment, and try again.`;
    }
    if (isLinkFailure(result)) {
      return `${linkFailure(result, this._entityName(link.target, link.control))}.`;
    }
    if (result === "nothing") return say`There was nothing to do, because the light is off.`;
    return splitCommand(link.command).seconds === null
      ? say`The bridge did this now.`
      : say`The bridge did this now, and it ends as it always does.`;
  }

  async _changeLinksNow(bridge, remove, add, paused = false) {
    try {
      await this._changeLinks(bridge, remove, add, paused);
      return true;
    } catch (error) {
      this._fire("hass-notification", { message: error.message });
      return false;
    }
  }

  async _removeLinks(bridge, links) {
    if (!(await this._changeLinksNow(bridge, links, []))) return;
    // To add one again says that its device is still the same, and only the user knows that
    const canUndo = links.every((link) => !link.new_key);
    const undo = () => this._changeLinksNow(bridge, [], links, links[0].paused);
    this._fire("hass-notification", {
      message: say`Removed from direct control`,
      duration: 8000,
      ...(canUndo ? { action: { text: say`Undo`, action: undo } } : {}),
    });
  }

  // One row for everything that does the same after the same thing has happened
  _linkRows(device, bridge) {
    const rows = new Map();
    for (const link of bridge?.links ?? []) {
      const { source, trigger, when, command, works, new_key: newKey, paused } = link;
      const id = JSON.stringify([source, trigger, when, command, works, newKey, paused]);
      rows.set(id, [...(rows.get(id) ?? []), link]);
    }
    // By device and by what happens, so that a row stays where it is when it is turned off
    const place = ([{ source, trigger, when, command }]) => {
      const from = this._data.devices.find((d) => d.mac === source);
      return [from ? this._name(from) : source, trigger, when, command];
    };
    const inOrder = (a, b) => {
      const [x, y] = [place(a), place(b)];
      const at = x.findIndex((part, i) => part !== y[i]);
      return at < 0 ? 0 : x[at].localeCompare(y[at], undefined, { numeric: true });
    };
    // On the page of a device, only what it starts and what it does
    return [...rows.values()]
      .filter(
        (links) =>
          !device || links.some(({ source, target }) => [source, target].includes(device.mac)),
      )
      .sort(inOrder);
  }

  // The first page has everything that a bridge does by itself
  _renderAllLinks(bridge) {
    const rows = this._linkRows(undefined, bridge);
    if (!rows.length) return nothing;
    const hasMore = this._data.bridges.length > 1;
    const shown = this._allLinks ? rows : rows.slice(0, LINK_ROWS);
    return html`<section class="card requests">
      <div class="heading">
        <h2 class="grow">${hasMore ? say`Direct control of ${this._bridgeName(bridge)}` : say`Direct control`}</h2>
        ${bridge.health.max_links
          ? html`<button @click=${() => (this._dialog = { kind: "link", bridge: bridge.name })}>
              ${icon("plus")} Add
            </button>`
          : nothing}
      </div>
      <ul>
        ${shown.map((links) => this._renderLinkRow(undefined, bridge, links))}
      </ul>
      ${rows.length > shown.length
        ? html`<button class="text more" @click=${() => (this._allLinks = true)}>
            Show all ${rows.length}
          </button>`
        : nothing}
    </section>`;
  }

  _renderLinks(device, bridge) {
    const rows = this._linkRows(device, bridge);
    const starts = this._triggers(device).length > 0;
    const obeys = this._controls(device).length > 0;
    const others = this._onSameBridge(device);
    const canAdd =
      bridge?.health.max_links &&
      ((starts && others.some((d) => this._controls(d).length)) ||
        (obeys && others.some((d) => this._triggers(d).length)));
    // Only a device with a button needs to know what is missing
    const hasEvents = device.entities.some((e) => e.trigger === "event");
    if (!canAdd && !hasEvents && !rows.length) return nothing;
    let hint = nothing;
    if (!bridge?.health.max_links) {
      hint = say`Update the bridge to let this device control a light without Home Assistant.`;
    } else if (hasEvents && !canAdd) {
      hint =
        say`This device could control a light, a switch, a fan or a blind without Home Assistant. No other device on its bridge has one yet.`;
    } else if (!rows.length) {
      hint = starts
        ? say`Let this device control a light, a switch, a fan or a blind without Home Assistant.`
        : say`Let a button or a sensor control this device without Home Assistant.`;
    }
    return html`<section class="card requests">
      <div class="heading">
        <h2 class="grow">Direct control</h2>
        ${canAdd
          ? html`<button
              @click=${() => (this._dialog = { kind: "link", mac: device.mac, bridge: bridge.name })}
            >
              ${icon("plus")} Add
            </button>`
          : nothing}
      </div>
      ${rows.length
        ? html`<ul>
            ${rows.map((links) => this._renderLinkRow(device, bridge, links))}
          </ul>`
        : nothing}
      ${hint === nothing
        ? nothing
        : html`<p class="hint">
            ${hint}
            ${canAdd ? say`The bridge does it, so it also works while Home Assistant restarts.` : nothing}
            <a href="${DOCS}/direct-control" target="_blank" rel="noreferrer">More about it</a>
          </p>`}
    </section>`;
  }

  _renderLinkRow(device, bridge, links) {
    const [link] = links;
    const { command, percent, kelvin, color, speed, position, seconds } = splitCommand(link.command);
    const [, does, , endText] = COMMANDS[command] ?? [, (what) => html`${command} ${what}`];
    const how = [
      percent === undefined ? "" : percentText(percent),
      kelvin === undefined ? "" : `${kelvin} K`,
      speed === undefined ? "" : say`speed ${speed}`,
    ].filter(Boolean);
    const find = (mac, key) =>
      this._data.devices.find((d) => d.mac === mac)?.entities.find((e) => e.key === key);
    const source = this._data.devices.find((d) => d.mac === link.source);
    const entity = find(link.source, link.trigger);
    const again = endText && sayMarked(endText);
    const later = seconds ? linkDelay(seconds) : "";
    let when = link.when;
    let end = later ? say`${again} after ${later}` : say`${again} when that ends`;
    if (entity?.trigger === "state") {
      when = this._stateName(entity, link.when);
      if (later) end = say`${again} ${later} after that ends`;
    } else if (entity?.trigger === "value") {
      const limits = splitLimits(link.when);
      const [first, last] = [limits.begin, limits.end].map((n) => withUnit(n, entity.unit));
      const isAbove = limits.side === "above";
      when = isAbove ? say`above ${first}` : say`below ${first}`;
      end = isAbove ? say`${again} below ${last}` : say`${again} above ${last}`;
      if (later) end = say`${end}, ${later} later`;
    }
    // What the bridge said last about one of them, and the worst of that
    const said = links.map((l) => l.last).filter(Boolean);
    const last = said.reduce((a, b) => (!a || b.at > a.at ? b : a), undefined);
    const failed = links
      .filter((l) => l.last && isLinkFailure(l.last.result))
      .sort((a, b) => resultRank(a.last.result) - resultRank(b.last.result))[0];
    const ran = {
      ran: (time) => say`Ran ${time}`,
      back: (time) => say`Ended ${time}`,
      nothing: (time) => say`Had nothing to do ${time}`,
    }[last?.result];
    // A button says when it was pressed, which is the same once the bridge says that it ran
    const now = link.works && !(ran && entity?.trigger === "event") ? this._stateNow(entity, link.when) : "";
    const canTry = link.works && !link.paused && (bridge.health.links_version ?? 1) >= RESULTS_VERSION;
    const tryId = JSON.stringify(links.map(plainLink));
    let problem = "";
    if (link.new_key) {
      problem = source
        ? say`${this._name(source)} was paired again. Is it still the same device?`
        : say`The device was paired again. Is it still the same device?`;
    } else if (!link.works) {
      const target = this._data.devices.find((d) => d.mac === link.target);
      problem =
        source && target && source.bridge !== target.bridge
          ? say`This waits until both devices have the same bridge.`
          : say`This doesn't work any more. One of the devices has changed.`;
    } else if (link.paused) {
      problem = say`Turned off for now`;
    } else {
      // Then nothing starts it, or the light doesn't hear of it
      const silent = [link.source, ...links.map((l) => l.target)]
        .map((mac) => this._data.devices.find((d) => d.mac === mac))
        .find((d) => d && this._isQuiet(d));
      if (silent) {
        problem = say`${this._name(silent)} is silent, so this does nothing until it is back.`;
      } else if (failed) {
        const name = this._entityName(failed.target, failed.control, device);
        problem = say`${ago(failed.last.at, this._now)}, ${linkFailure(failed.last.result, name)}.`;
      }
    }
    const targets = listParts(
      links.map((l) => html`<b>${this._entityName(l.target, l.control, device)}</b>`),
    );
    let rule = does(targets, position);
    if (how.length) rule = html`${rule} at ${how.join(", ")}`;
    if (color !== undefined) {
      rule = html`${rule} in
        <span
          class="swatch"
          role="img"
          aria-label="the color ${color}"
          title=${color}
          style="background: ${color}"
        ></span>`;
    }
    const turn = (event) => {
      // Back to what Lit knows, so that it sees every change
      event.target.checked = !link.paused;
      this._changeLinksNow(bridge, links, links, !link.paused);
    };
    return html`<li class="link ${link.new_key ? "asks" : ""} ${link.paused ? "paused" : ""}">
      <div class="rule grow">
        <span class="side">
          ${link.works
            ? this._renderStateIcon(entity, "gesture-tap")
            : html`<span class="tint warn">${icon("link-variant-off")}</span>`}
          <span>
            <b>${this._entityName(link.source, link.trigger, device)}</b> ${when}
            ${now ? html`<small>${now}</small>` : nothing}
          </span>
        </span>
        ${icon("arrow-right")}
        <span class="side">
          ${this._renderStateIcon(find(link.target, link.control), "lightbulb-outline")}
          <span>
            ${rule}
            ${seconds === null ? nothing : html`<small>${end}</small>`}
            ${command === "NEXT" ? html`<small>The next one with each press</small>` : nothing}
            ${ran && !link.paused && !failed
              ? html`<small class="last">${ran(ago(last.at, this._now).toLowerCase())}</small>`
              : nothing}
          </span>
        </span>
        ${problem ? html`<small class="problem">${problem}</small>` : nothing}
      </div>
      <span class="answers">
        ${link.new_key
          ? html`<button
              class="text"
              @click=${() => this._changeLinksNow(bridge, links, links, link.paused)}
            >
              Use again
            </button>`
          : nothing}
        ${link.works
          ? html`<input
                type="checkbox"
                role="switch"
                class="switch"
                aria-label="On"
                title=${link.paused ? say`Turn on again` : say`Turn off for now`}
                .checked=${!link.paused}
                @change=${turn}
              />
              ${canTry
                ? this._renderIconButton(
                    "play",
                    say`Try it now`,
                    () => this._tryLinks(bridge, links),
                    this._trying === tryId,
                  )
                : nothing}
              ${this._renderIconButton("pencil", say`Change`, () => {
                this._dialog = this._linkDialog(device, bridge, links);
              })}`
          : nothing}
        ${this._renderIconButton("close", say`Remove`, () => this._removeLinks(bridge, links))}
      </span>
    </li>`;
  }

  // The dialog with what the links of a row have. On the first page, it is for no device
  _linkDialog(device, bridge, links) {
    const [link] = links;
    const { command, percent, kelvin, color, speed, position, seconds } = splitCommand(link.command);
    const source = this._data.devices.find((d) => d.mac === link.source);
    let tint;
    if (kelvin !== undefined) tint = "white";
    if (color !== undefined) tint = "color";
    const dialog = {
      kind: "link", mac: device?.mac, bridge: bridge.name, links, command, percent, seconds,
      tint, kelvin, color, speed, position,
      paused: link.paused,
      from: `${link.source} ${link.trigger} ${link.when}`,
      to: links.map((l) => `${l.target} ${l.control}`),
    };
    if (seconds && !LINK_DELAYS.includes(seconds)) Object.assign(dialog, ownDelay(seconds));
    if (source?.entities.find((e) => e.key === link.trigger)?.trigger !== "value") return dialog;
    const { side, begin, end } = splitLimits(link.when);
    return { ...dialog, from: `${link.source} ${link.trigger} ${side}`, begin, end };
  }

  _renderLinkDialog(dialog) {
    const device = this._dialogDevice(dialog);
    const bridge = this._bridge(device?.bridge ?? dialog.bridge);
    if (!bridge || (dialog.mac && !device)) return this._renderGone();
    // The device of the page comes first
    const all = device
      ? [device, ...this._onSameBridge(device)]
      : this._byName(this._data.devices.filter((d) => d.bridge === bridge.name));
    const controlsFor = (source) =>
      all.filter((d) => d !== source).flatMap((d) => this._controls(d));
    // On its page, what this device starts elsewhere, and what starts something here
    const hasOwn = !device || this._controls(device).length > 0;
    const triggers = all
      .flatMap((d) => this._triggers(d))
      .filter((t) => (t.device === device || hasOwn) && controlsFor(t.device).length);
    if (!triggers.length) return this._renderGone();
    const idOf = (t) => `${t.device.mac} ${t.key} ${t.when}`;
    const from = dialog.from ?? dialog.shown?.from;
    const trigger = triggers.find((t) => idOf(t) === from) ?? triggers[0];
    const controls = controlsFor(trigger.device);
    // One or more, which all do the same. Without a choice, it is the only one that fits
    const placeOf = (c) => `${c.device.mac} ${c.key}`;
    const here = controls.filter((c) => c.device === device);
    const only = [here, controls].find((list) => list.length === 1) ?? [];
    // What somebody has seen already stays, also if another device comes meanwhile
    const seen = dialog.shown?.from === idOf(trigger) ? dialog.shown.to : only.map(placeOf);
    const to = dialog.to ?? seen;
    const chosen = controls.filter((c) => to.includes(placeOf(c)));
    this._shownLink = { from: idOf(trigger), to: chosen.map(placeOf) };
    // Toggling and dimming are for a button. What follows a sensor has to know what it does
    const version = bridge.health.links_version ?? 1;
    const isOffered = (c) =>
      (trigger.kind === "event" || !["TOGGLE", "NEXT", ...DIMMING].includes(c)) &&
      (version >= 2 || !DIMMING.includes(c)) &&
      (version >= ONE_BUTTON_VERSION || c !== "NEXT");
    const shared = (list) =>
      (list[0]?.commands ?? []).filter(
        (c) => isOffered(c) && list.every((other) => other.commands.includes(c)),
      );
    const commands = shared(chosen);
    const command = commands.includes(dialog.command) ? dialog.command : commands[0];
    // A light and a blind have nothing that both can do
    const fits = (c) => chosen.includes(c) || shared([...chosen, c]).length > 0;
    const canDim = command === "ON" && chosen.every((c) => c.commands.includes(DIMMING[0]));
    const percent = canDim ? dialog.percent : undefined;
    // What all of them can be set to, from the lowest to the highest that every one takes
    const range = (name) => {
      const all = chosen.map((c) => c.values[name]);
      if (!all.length || all.includes(undefined)) return undefined;
      return [Math.max(...all.map(([low]) => low)), Math.min(...all.map(([, high]) => high))];
    };
    const mireds = command === "ON" ? range("color_temp") : undefined;
    const tints = [
      undefined,
      ...(mireds ? ["white"] : []),
      ...(command === "ON" && range("color") ? ["color"] : []),
    ];
    const tint = tints.includes(dialog.tint) ? dialog.tint : undefined;
    // Rounded as the values themselves, or the field could refuse what is set already
    const kelvins = mireds && [toKelvin(mireds[1]), toKelvin(mireds[0])];
    const kelvin = tint === "white" ? dialog.kelvin : undefined;
    const color = tint === "color" ? (dialog.color ?? "#ffffff") : undefined;
    // Fans count their speeds differently, so one field is only for those that count alike
    const speeds = command === "ON" ? range("speed") : undefined;
    const sameSpeeds = speeds && chosen.every((c) => c.values.speed[1] === speeds[1]);
    const speed = sameSpeeds ? dialog.speed : undefined;
    const position = command === "POSITION" ? dialog.position : undefined;

    const canEnd =
      Boolean(COMMANDS[command]?.[2]) && version >= (command === "TOGGLE" ? ONE_BUTTON_VERSION : 2);
    const isPresence = PRESENCE.includes(trigger.deviceClass) && trigger.when === "on";
    let usualSeconds = isPresence ? 300 : null;
    if (trigger.kind === "value") usualSeconds = 0;
    let seconds = dialog.seconds === undefined ? usualSeconds : dialog.seconds;
    if (!canEnd || (trigger.kind === "event" && seconds === 0)) seconds = null;
    const ends = seconds !== null;
    // A time that is not in the list
    const isOwn = ends && Boolean(dialog.own);
    const unitSize = dialog.unit ?? 60;
    if (isOwn) seconds = dialog.amount === undefined ? NaN : Math.round(dialog.amount * unitSize);
    const unit = trigger.unit ? ` (${trigger.unit})` : "";
    const begin = dialog.begin;
    const end = dialog.end ?? (begin === undefined ? undefined : usualEnd(trigger.when, begin, trigger.unit));
    const when = trigger.kind === "value" ? `${trigger.when} ${begin} ${end}` : trigger.when;

    const change = (fields) => (this._dialog = { ...this._dialog, ...fields });
    const named = (item) =>
      item.device === device ? item.name : `${this._name(item.device)}: ${item.name}`;
    const choose = (label, options, chosen, text, pick) => html`<label class="field">
      <span>${label}</span>
      <select
        ?disabled=${dialog.busy}
        @change=${(e) => {
          const picked = options[e.target.selectedIndex];
          // Back to what Lit knows, so that it sees every change
          e.target.selectedIndex = options.indexOf(chosen);
          change(pick(picked));
        }}
      >
        ${options.map((o) => html`<option .selected=${o === chosen}>${text(o)}</option>`)}
      </select>
    </label>`;
    const ask = (label, value, limits, pick) => html`<label class="field">
      <span>${label}</span>
      <input
        type="number"
        step=${limits.step ?? "any"}
        ?required=${!limits.optional}
        placeholder=${limits.optional ?? nothing}
        min=${limits.min ?? nothing}
        max=${limits.max ?? nothing}
        .value=${value === undefined ? "" : String(value)}
        ?disabled=${dialog.busy}
        @change=${(e) => change(pick(e.target.value === "" ? undefined : Number(e.target.value)))}
      />
    </label>`;
    const chips = (label, id, options, chosen, text, pick) => html`<div>
      <span class="legend" id=${id}>${label}</span>
      <div class="chips" role="group" aria-labelledby=${id}>
        ${options.map(
          (o) =>
            html`<button
              type="button"
              aria-pressed=${o === chosen}
              ?disabled=${dialog.busy}
              @click=${() => change(pick(o))}
            >
              ${text(o)}
            </button>`,
        )}
      </div>
    </div>`;

    // Under the name of its device, if there is more than one
    const byDevice = all
      .map((d) => [d, triggers.filter((t) => t.device === d)])
      .filter(([, list]) => list.length);
    const options = (list) =>
      list.map((t) => html`<option value=${idOf(t)} .selected=${t === trigger}>${t.name}</option>`);
    const pickTrigger = (e) => {
      const from = e.target.value;
      // Back to what Lit knows, so that it sees every change
      e.target.value = idOf(trigger);
      change({ from, begin: undefined, end: undefined, seconds: undefined, own: false });
    };
    const pickControl = (control, isOn) =>
      change({
        to: controls.filter((c) => (c === control ? isOn : chosen.includes(c))).map(placeOf),
        command,
      });

    const delays = trigger.kind === "event" ? LINK_DELAYS : [0, ...LINK_DELAYS];
    const delayLabel = {
      event: say`After`,
      state: say`After that ends`,
      value: say`After that`,
    }[trigger.kind];
    const delayText = (s) => {
      if (s === "own") return say`Another time`;
      return s ? linkDelay(s) : say`At once`;
    };
    const pickDelay = (s) =>
      s === "own" ? { own: true, ...ownDelay(seconds) } : { own: false, seconds: s };
    const again = COMMANDS[command]?.[2];
    const startEnd = () => {
      if (ends) return {};
      return { seconds: trigger.kind === "event" ? 300 : (usualSeconds ?? 0), own: false };
    };
    const isAbove = trigger.when === "above";
    const now = trigger.kind === "value" ? this._stateNow(trigger.entity) : "";
    let endHint = "";
    if (ends && trigger.kind === "event") {
      const again = say`If it happens again, the time starts again.`;
      const stays = {
        ON: say`What is on already stays on.`,
        OFF: say`What is off already stays off.`,
      }[command];
      endHint =
        command === "TOGGLE"
          ? say`A press turns it on for this time. A press while it is on turns it off at once.`
          : [again, stays].filter(Boolean).join(" ");
    } else if (ends) {
      endHint = say`If the sensor falls silent, that counts as the end.`;
    } else if (trigger.kind === "value" && end !== undefined) {
      const limit = withUnit(end, trigger.unit);
      endHint = isAbove
        ? say`It happens again only after the value was below ${limit} in between.`
        : say`It happens again only after the value was above ${limit} in between.`;
    }
    // The bridge keeps one answer to the same thing for each control
    const placed = (l) => [l.source, l.trigger, l.when, l.target, l.control].join(" ");
    const edited = (dialog.links ?? []).map(placed);
    const taken = (bridge.links ?? []).filter((l) => !edited.includes(placed(l))).map(placed);
    const replaced = chosen.filter((c) =>
      taken.includes(placed({
        source: trigger.device.mac, trigger: trigger.key, when, target: c.device.mac, control: c.key,
      })),
    );

    const save = (submit) => {
      submit.preventDefault();
      this._run(async () => {
        const links = chosen.map((control) => ({
          source: trigger.device.mac,
          trigger: trigger.key,
          when,
          target: control.device.mac,
          control: control.key,
          command: joinCommand({
            command,
            percent,
            mireds: kelvin && Math.min(mireds[1], Math.max(mireds[0], Math.round(1e6 / kelvin))),
            color,
            speed,
            position,
            seconds,
          }),
        }));
        await this._changeLinks(bridge, dialog.links ?? [], links, dialog.paused);
        return undefined;
      });
    };
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Direct control</h2>
      <label class="field">
        <span>When this happens</span>
        <select ?disabled=${dialog.busy} @change=${pickTrigger}>
          ${byDevice.length === 1 && byDevice[0][0] === device
            ? options(triggers)
            : byDevice.map(
                ([d, list]) => html`<optgroup label=${this._name(d)}>${options(list)}</optgroup>`,
              )}
        </select>
      </label>
      ${trigger.kind === "value"
        ? html`${ask(`${isAbove ? say`Above` : say`Below`}${unit}`, begin, {}, (n) => ({
              begin: n,
              end: undefined,
            }))}
            ${now ? html`<p class="hint">${now}</p>` : nothing}`
        : nothing}
      <div>
        <span class="legend" id="link-controls">Control this</span>
        <div class="picks" role="group" aria-labelledby="link-controls">
          ${controls.map(
            (c) =>
              html`<label class="pick" title=${fits(c) ? "" : say`It can't do the same as the others`}>
                <input
                  type="checkbox"
                  .checked=${chosen.includes(c)}
                  ?disabled=${dialog.busy || !fits(c)}
                  @change=${(e) => pickControl(c, e.target.checked)}
                />
                ${this._renderStateIcon(c.entity, "lightbulb-outline")}
                <span class="grow">${named(c)}</span>
              </label>`,
          )}
        </div>
      </div>
      ${chosen.length
        ? chips(say`Do this`, "link-command", commands, command, (c) => (COMMANDS[c] ? sayMarked(COMMANDS[c][0]) : c), (c) => ({
            command: c,
          }))
        : nothing}
      ${canDim
        ? ask(say`Brightness (%)`, percent, { min: 1, max: 100, optional: say`As it was` }, (n) => ({
            percent: n,
          }))
        : nothing}
      ${tints.length > 1
        ? choose(
            say`Light color`,
            tints,
            tint,
            (t) => ({ white: say`Warm or cold white`, color: say`A color` })[t] ?? say`As it was`,
            (t) =>
              t === "white"
                ? { tint: t, kelvin: dialog.kelvin ?? Math.min(kelvins[1], Math.max(kelvins[0], 2700)) }
                : { tint: t },
          )
        : nothing}
      ${tint === "white"
        ? html`${ask(
              say`Color temperature (K)`,
              kelvin,
              { min: kelvins[0], max: kelvins[1], step: 1 },
              (n) => ({ kelvin: n }),
            )}
            <p class="hint">A low number is warm, as a candle with 2000. Daylight has 6500.</p>`
        : nothing}
      ${tint === "color"
        ? html`<label class="field">
            <span>Pick the color</span>
            <input
              type="color"
              .value=${color}
              ?disabled=${dialog.busy}
              @change=${(e) => change({ color: e.target.value })}
            />
          </label>`
        : nothing}
      ${sameSpeeds
        ? ask(
            say`Speed (${speeds[0]} to ${speeds[1]})`,
            speed,
            { min: speeds[0], max: speeds[1], step: 1, optional: say`As it was` },
            (n) => ({ speed: n }),
          )
        : nothing}
      ${command === "POSITION"
        ? html`${ask(say`Position (%)`, position, { min: 0, max: 100, step: 1 }, (n) => ({
              position: n,
            }))}
            <p class="hint">0% is closed, and 100% is open.</p>`
        : nothing}
      ${command === "NEXT"
        ? html`<p class="hint">
            ${commands.includes("STOP")
              ? say`Each press does the next of open, stop, close and stop.`
              : say`Each press opens it or closes it, in turn.`}
          </p>`
        : nothing}
      ${canEnd
        ? chips(say`And then`, "link-end", [null, again], ends ? again : null, (o) => (o ? sayMarked(o) : say`Nothing`), (o) =>
            o ? startEnd() : { seconds: null, own: false },
          )
        : nothing}
      ${ends && trigger.kind === "value"
        ? ask(
            `${isAbove ? say`Below` : say`Above`}${unit}`,
            end,
            trigger.when === "above" ? { max: begin } : { min: begin },
            (n) => ({ end: n }),
          )
        : nothing}
      ${ends ? choose(delayLabel, [...delays, "own"], isOwn ? "own" : seconds, delayText, pickDelay) : nothing}
      ${isOwn
        ? html`<div class="pair">
            ${ask(
              say`How long`,
              dialog.amount,
              { min: 1, max: Math.floor(MAX_LINK_DELAY / unitSize), step: 1 },
              (n) => ({ amount: n }),
            )}
            ${choose(
              say`Unit`,
              LINK_UNITS,
              LINK_UNITS.find(([size]) => size === unitSize),
              ([, name]) => sayMarked(name),
              ([size]) => ({ unit: size }),
            )}
          </div>`
        : nothing}
      ${endHint ? html`<p class="hint">${endHint}</p>` : nothing}
      ${replaced.map(
        (c) => html`<p class="hint">
          ${named(c)} already does something else when this happens. This takes its place.
        </p>`,
      )}
      ${chosen
        .filter((c) => !c.device.awake)
        .map(
          (c) => html`<p class="hint">
            ${this._name(c.device)} seems to sleep. It does this only if it wakes up within a minute.
          </p>`,
        )}
      <p class="hint">
        ${dialog.paused
          ? say`This is turned off for now, and stays off.`
          : say`The bridge does this by itself. If an automation already does the same, turn it off, or both will act.`}
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy || !command}>
          ${dialog.links ? say`Save` : say`Add`}
        </button>
      </div>
    </form>`;
  }
};
