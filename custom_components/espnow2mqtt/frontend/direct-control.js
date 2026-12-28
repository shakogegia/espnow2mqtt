// Direct control: what a bridge does by itself when a device says something.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { placeOfLink } from "./automations.js";
import { html, nothing } from "./lit.js";
import {
  DOCS, LINK_ROWS, icon, number, duration, ago, capital, count, macWithColons, COMMANDS, ONE_BUTTON_VERSION,
  RESULTS_VERSION, ONLY_IF_VERSION, linkFailure, resultRank, isLinkFailure, plainLink, samePlace, DIMMING, LINK_DELAYS, MAX_LINK_DELAY, LINK_UNITS,
  PRESENCE, speed, linkDelay, withUnit, splitOnlyIf, ownDelay, toKelvin, splitCommand, joinCommand, splitLimits, usualEnd,
} from "./words.js";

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
        return ["above", "below"].map((when) => ({ ...from, when, name: `${e.name} goes ${when}` }));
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
      return `Last time ${ago(state.state, this._now).toLowerCase()}`;
    }
    const now = this.hass.formatEntityState(state);
    return `Now ${now.charAt(0).toLowerCase()}${now.slice(1)}`; // but not the C of °C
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
    if (result === "no_answer") return "The bridge did not answer. Check that it is online.";
    if (result === "unknown") {
      return "The bridge doesn't do this by itself yet. Wait a moment, and try again.";
    }
    if (isLinkFailure(result)) {
      return `${linkFailure(result, this._entityName(link.target, link.control))}.`;
    }
    if (result === "unmet") return `Nothing happened, because ${this._onlyIf(link.only_if)?.wasNot}.`;
    if (result === "nothing") return "There was nothing to do, because the light is off.";
    return splitCommand(link.command).seconds === null
      ? "The bridge did this now."
      : "The bridge did this now, and it ends as it always does.";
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
      message: "Removed from direct control",
      duration: 8000,
      ...(canUndo ? { action: { text: "Undo", action: undo } } : {}),
    });
  }

  // Does something, says what it was, and can undo it
  async _doWithUndo(message, act, undo) {
    const run = async (action) => {
      try {
        await action();
        return true;
      } catch (error) {
        this._fire("hass-notification", { message: error.message });
        return false;
      }
    };
    if (!(await run(act))) return;
    this._fire("hass-notification", {
      message,
      duration: 8000,
      action: { text: "Undo", action: () => run(undo) },
    });
  }

  // One row for everything that does the same after the same thing has happened
  _linkRows(device, bridge) {
    const rows = new Map();
    for (const link of bridge?.links ?? []) {
      const { source, trigger, when, command, only_if: onlyIf, works, new_key: newKey, paused } = link;
      const id = JSON.stringify([source, trigger, when, command, onlyIf, works, newKey, paused]);
      rows.set(id, [...(rows.get(id) ?? []), link]);
    }
    // By device and by what happens, so that a row stays where it is when it is turned off
    const place = ([{ source, trigger, when, command, only_if: onlyIf }]) => {
      const from = this._data.devices.find((d) => d.mac === source);
      return [from ? this._name(from) : source, trigger, when, command, onlyIf ?? ""];
    };
    const inOrder = (a, b) => {
      const [x, y] = [place(a), place(b)];
      const at = x.findIndex((part, i) => part !== y[i]);
      return at < 0 ? 0 : x[at].localeCompare(y[at], undefined, { numeric: true });
    };
    // On the page of a device, only what it starts, what it does and what looks at it
    return [...rows.values()]
      .filter(
        (links) =>
          !device ||
          links.some(({ source, target, only_if: onlyIf }) =>
            [source, target, splitOnlyIf(onlyIf)?.mac].includes(device.mac),
          ),
      )
      .sort(inOrder);
  }

  // The first page has everything that a bridge does by itself
  _renderAllLinks(bridge) {
    const rows = this._linkRows(undefined, bridge);
    if (!rows.length && !this._movable(undefined, bridge).length) return nothing;
    const of = this._data.bridges.length > 1 ? ` of ${this._bridgeName(bridge)}` : "";
    const shown = this._allLinks ? rows : rows.slice(0, LINK_ROWS);
    return html`<section class="card requests">
      <div class="heading">
        <h2 class="grow">Direct control${of}</h2>
        ${bridge.health.max_links
          ? html`<button @click=${() => (this._dialog = { kind: "link", bridge: bridge.name, heard: [] })}>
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
      ${this._renderMovable(undefined, bridge)}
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
      hint = "Update the bridge to let this device control a light without Home Assistant.";
    } else if (hasEvents && !canAdd) {
      hint =
        "This device could control a light, a switch, a fan or a blind without Home Assistant. No other device on its bridge has one yet.";
    } else if (!rows.length) {
      hint = starts
        ? "Let this device control a light, a switch, a fan or a blind without Home Assistant."
        : "Let a button or a sensor control this device without Home Assistant.";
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
            ${canAdd ? "The bridge does it, so it also works while Home Assistant restarts." : nothing}
            <a href="${DOCS}/direct-control" target="_blank" rel="noreferrer">More about it</a>
          </p>`}
      ${this._renderMovable(device, bridge)}
    </section>`;
  }

  _renderLinkRow(device, bridge, links) {
    const [link] = links;
    const { command, percent, kelvin, color, speed, position, seconds } = splitCommand(link.command);
    const [, does, , again] = COMMANDS[command] ?? [, command];
    const how = [
      percent === undefined ? "" : `${percent}%`,
      kelvin === undefined ? "" : `${kelvin} K`,
      speed === undefined ? "" : `speed ${speed}`,
    ].filter(Boolean);
    const find = (mac, key) =>
      this._data.devices.find((d) => d.mac === mac)?.entities.find((e) => e.key === key);
    const source = this._data.devices.find((d) => d.mac === link.source);
    const entity = find(link.source, link.trigger);
    let when = link.when;
    let end = seconds ? `after ${linkDelay(seconds)}` : "when that ends";
    if (entity?.trigger === "state") {
      when = this._stateName(entity, link.when);
      if (seconds) end = `${linkDelay(seconds)} after that ends`;
    } else if (entity?.trigger === "value") {
      const limits = splitLimits(link.when);
      when = `${limits.side} ${withUnit(limits.begin, entity.unit)}`;
      end = `${limits.side === "above" ? "below" : "above"} ${withUnit(limits.end, entity.unit)}`;
      if (seconds) end += `, ${linkDelay(seconds)} later`;
    }
    // What the bridge said last about one of them, and the worst of that
    const said = links.map((l) => l.last).filter(Boolean);
    const last = said.reduce((a, b) => (!a || b.at > a.at ? b : a), undefined);
    const failed = links
      .filter((l) => l.last && isLinkFailure(l.last.result))
      .sort((a, b) => resultRank(a.last.result) - resultRank(b.last.result))[0];
    const only = this._onlyIf(link.only_if, device);
    const ran = { ran: "Ran", back: "Ended", nothing: "Had nothing to do", unmet: "Did nothing" }[last?.result];
    const why = last?.result === "unmet" && only ? `, because ${only.wasNot}` : "";
    const onlyNow = link.works && !link.paused && only?.entity ? this._stateNow(only.entity) : "";
    // A button says when it was pressed, which is the same once the bridge says that it ran
    const now = link.works && !(ran && entity?.trigger === "event") ? this._stateNow(entity, link.when) : "";
    const canTry = link.works && !link.paused && (bridge.health.links_version ?? 1) >= RESULTS_VERSION;
    const tryId = JSON.stringify(links.map(plainLink));
    let problem = "";
    if (link.new_key) {
      problem = `${source ? this._name(source) : "The device"} was paired again. Is it still the same device?`;
    } else if (!link.works) {
      const target = this._data.devices.find((d) => d.mac === link.target);
      problem =
        source && target && source.bridge !== target.bridge
          ? "This waits until both devices have the same bridge."
          : "This doesn't work any more. One of the devices has changed.";
      if (source && target && only?.mac && source.bridge === target.bridge) {
        if (!only.entity) problem = "What this looks at is gone, so it does nothing. Remove it, and add it again.";
        else if (only.device.bridge !== source.bridge) {
          problem = `This waits until ${this._name(only.device)} has the same bridge as the others.`;
        }
      }
    } else if (link.paused) {
      problem = "Turned off for now";
    } else if (only && (bridge.health.links_version ?? 1) < ONLY_IF_VERSION) {
      problem = "The firmware of the bridge is too old for this, so it does nothing. Update the bridge.";
    } else {
      // Then nothing starts it, or the light doesn't hear of it
      const silent = [link.source, ...links.map((l) => l.target)]
        .map((mac) => this._data.devices.find((d) => d.mac === mac))
        .find((d) => d && this._isQuiet(d));
      if (silent) {
        problem = `${this._name(silent)} is silent, so this does nothing until it is back.`;
      } else if (failed) {
        const name = this._entityName(failed.target, failed.control, device);
        problem = `${ago(failed.last.at, this._now)}, ${linkFailure(failed.last.result, name)}.`;
      } else if (only?.device && this._isQuiet(only.device)) {
        problem = `${this._name(only.device)} is silent, so this happens in any case until it is back.`;
      }
    }
    const between = (i) => (i === 0 ? "" : i === links.length - 1 ? " and " : ", ");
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
            ${only ? html`<small>Only if ${only.says}${onlyNow ? `. ${onlyNow}` : ""}</small>` : nothing}
          </span>
        </span>
        ${icon("arrow-right")}
        <span class="side">
          ${this._renderStateIcon(find(link.target, link.control), "lightbulb-outline")}
          <span>
            ${does}
            ${links.map(
              (l, i) => html`${between(i)}<b>${this._entityName(l.target, l.control, device)}</b>`,
            )}${how.length ? ` at ${how.join(", ")}` : nothing}
            ${position === undefined ? nothing : `to ${position}%`}
            ${color === undefined
              ? nothing
              : html`in
                  <span
                    class="swatch"
                    role="img"
                    aria-label="the color ${color}"
                    title=${color}
                    style="background: ${color}"
                  ></span>`}
            ${seconds === null ? nothing : html`<small>${again} ${end}</small>`}
            ${command === "NEXT" ? html`<small>The next one with each press</small>` : nothing}
            ${ran && !link.paused && !failed
              ? html`<small class="last">${ran} ${ago(last.at, this._now).toLowerCase()}${why}</small>`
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
                title=${link.paused ? "Turn on again" : "Turn off for now"}
                .checked=${!link.paused}
                @change=${turn}
              />
              ${canTry
                ? this._renderIconButton(
                    "play",
                    "Try it now",
                    () => this._tryLinks(bridge, links),
                    this._trying === tryId,
                  )
                : nothing}
              ${this._renderIconButton("pencil", "Change", () => {
                this._dialog = this._linkDialog(device, bridge, links);
              })}`
          : nothing}
        ${this._renderIconButton("close", "Remove", () => this._removeLinks(bridge, links))}
      </span>
      ${link.works && !link.paused
        ? this._automationsLike(bridge, links).map((like) => this._renderSameAutomation(like, true))
        : nothing}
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
    const only = this._onlyIf(link.only_if);
    if (only) {
      const { kind, mac, key, is, side, limit, start, stop } = only;
      const isDark = side === "below" && only.entity?.device_class === "illuminance";
      Object.assign(dialog, { check: isDark ? "dark" : kind, checkOf: `${mac} ${key}`, is, side, limit, start, stop });
    }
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
    // On the first page, nothing has to come from the list while the dialog listens
    const awaits = Boolean(dialog.heard && !dialog.from);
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
    // What it does depends on what starts it
    const known = awaits ? undefined : commands[0];
    const command = known && commands.includes(dialog.command) ? dialog.command : known;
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
      list.map((t) => html`<option value=${idOf(t)} .selected=${!awaits && t === trigger}>${t.name}</option>`);
    const pickTrigger = (e) => {
      const from = e.target.value;
      // Back to what Lit knows, so that it sees every change
      e.target.value = awaits ? "" : idOf(trigger);
      change({ from, begin: undefined, end: undefined, seconds: undefined, own: false, heard: undefined });
    };
    const useTrigger = (t) => {
      const isOther = awaits || t.device !== trigger.device || t.key !== trigger.key;
      // A value has two sides, and what somebody has typed for one of them stays
      if (!isOther && t.kind === "value") return change({ heard: undefined });
      const rest = isOther ? { begin: undefined, end: undefined, seconds: undefined, own: false } : {};
      return change({ from: idOf(t), ...rest, heard: undefined });
    };
    const pickControl = (control, isOn) =>
      change({
        to: controls.filter((c) => (c === control ? isOn : chosen.includes(c))).map(placeOf),
        command,
      });

    const delays = trigger.kind === "event" ? LINK_DELAYS : [0, ...LINK_DELAYS];
    const delayLabel = { event: "After", state: "After that ends", value: "After that" }[trigger.kind];
    const delayText = (s) => {
      if (s === "own") return "Another time";
      return s ? linkDelay(s) : "At once";
    };
    const pickDelay = (s) =>
      s === "own" ? { own: true, ...ownDelay(seconds) } : { own: false, seconds: s };
    const again = COMMANDS[command]?.[2];
    const startEnd = () => {
      if (ends) return {};
      return { seconds: trigger.kind === "event" ? 300 : (usualSeconds ?? 0), own: false };
    };
    const otherSide = trigger.when === "above" ? "below" : "above";
    const now = trigger.kind === "value" ? this._stateNow(trigger.entity) : "";
    let endHint = "";
    if (ends && trigger.kind === "event") {
      const stays = { ON: " What is on already stays on.", OFF: " What is off already stays off." };
      endHint =
        command === "TOGGLE"
          ? "A press turns it on for this time. A press while it is on turns it off at once."
          : `If it happens again, the time starts again.${stays[command] ?? ""}`;
    } else if (ends) {
      endHint = "If the sensor falls silent, that counts as the end.";
    } else if (trigger.kind === "value" && end !== undefined) {
      endHint = `It happens again only after the value was ${otherSide} ${withUnit(end, trigger.unit)} in between.`;
    }
    // With a single one, there is nothing to find out
    const blinks = controls.length > 1 ? controls.filter((c) => this._canBlink(c)) : [];
    const onlyIf = this._onlyIfChoice(dialog, all, trigger, version);
    // The bridge keeps one answer to the same thing for each control
    const edited = (dialog.links ?? []).map(placeOfLink);
    const others = (bridge.links ?? []).filter((l) => !edited.includes(placeOfLink(l)));
    const linkTo = (c) => ({
      source: trigger.device.mac, trigger: trigger.key, when, target: c.device.mac, control: c.key,
      only_if: onlyIf.text,
    });
    const replaced = (command ? chosen : []).filter((c) => others.some((l) => samePlace(l, linkTo(c))));
    const alike = this._automationsLike(
      bridge,
      command ? chosen.map((c) => ({ ...linkTo(c), command })) : [],
    ).filter(({ automation }) => automation.entity_id !== dialog.moves?.entity_id);
    let note =
      "The bridge does this by itself. If an automation already does the same, turn it off, or both will act.";
    if (alike.length) note = "The bridge does this by itself.";
    if (dialog.moves) {
      note = `The bridge does this instead of the automation ${dialog.moves.name}, which is turned off then. It is not deleted.`;
    }
    if (dialog.paused) note = "This is turned off for now, and stays off.";

    const save = (submit) => {
      submit.preventDefault();
      this._run(async () => {
        if (onlyIf.kind === "time" && onlyIf.start === onlyIf.stop) throw new Error("Choose two different times.");
        const links = chosen.map((control) => ({
          ...linkTo(control),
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
        // If this fails, the new row says that both act
        if (dialog.moves) this._turnAutomationOff(dialog.moves);
        return undefined;
      });
    };
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Direct control</h2>
      <label class="field">
        <span>When this happens</span>
        <select id="link-when" ?disabled=${dialog.busy} @change=${pickTrigger}>
          ${awaits ? html`<option value="" disabled .selected=${true}>Choose, or press the button</option>` : nothing}
          ${byDevice.length === 1 && byDevice[0][0] === device
            ? options(triggers)
            : byDevice.map(
                ([d, list]) => html`<optgroup label=${this._name(d)}>${options(list)}</optgroup>`,
              )}
        </select>
      </label>
      ${this._renderListen(dialog, triggers, useTrigger)}
      ${trigger.kind === "value" && !awaits
        ? html`${ask(`${capital(trigger.when)}${unit}`, begin, {}, (n) => ({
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
              html`<div class="choice">
                <label class="pick grow" title=${fits(c) ? "" : "It can't do the same as the others"}>
                  <input
                    type="checkbox"
                    .checked=${chosen.includes(c)}
                    ?disabled=${dialog.busy || !fits(c)}
                    @change=${(e) => pickControl(c, e.target.checked)}
                  />
                  ${this._renderStateIcon(c.entity, "lightbulb-outline")}
                  <span class="grow">${named(c)}</span>
                </label>
                ${blinks.includes(c) ? this._renderBlink(c, named(c)) : nothing}
              </div>`,
          )}
        </div>
        ${blinks.length
          ? html`<p class="hint">Blink turns it off and on once, so you see which one it is.</p>`
          : nothing}
      </div>
      ${command
        ? chips("Do this", "link-command", commands, command, (c) => COMMANDS[c]?.[0] ?? c, (c) => ({
            command: c,
          }))
        : nothing}
      ${canDim
        ? ask("Brightness (%)", percent, { min: 1, max: 100, optional: "As it was" }, (n) => ({
            percent: n,
          }))
        : nothing}
      ${tints.length > 1
        ? choose(
            "Light color",
            tints,
            tint,
            (t) => ({ white: "Warm or cold white", color: "A color" })[t] ?? "As it was",
            (t) =>
              t === "white"
                ? { tint: t, kelvin: dialog.kelvin ?? Math.min(kelvins[1], Math.max(kelvins[0], 2700)) }
                : { tint: t },
          )
        : nothing}
      ${tint === "white"
        ? html`${ask(
              "Color temperature (K)",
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
            `Speed (${speeds[0]} to ${speeds[1]})`,
            speed,
            { min: speeds[0], max: speeds[1], step: 1, optional: "As it was" },
            (n) => ({ speed: n }),
          )
        : nothing}
      ${command === "POSITION"
        ? html`${ask("Position (%)", position, { min: 0, max: 100, step: 1 }, (n) => ({
              position: n,
            }))}
            <p class="hint">0% is closed, and 100% is open.</p>`
        : nothing}
      ${command === "NEXT"
        ? html`<p class="hint">
            ${commands.includes("STOP")
              ? "Each press does the next of open, stop, close and stop."
              : "Each press opens it or closes it, in turn."}
          </p>`
        : nothing}
      ${command
        ? this._renderOnlyIf(onlyIf, { choose, ask, chips, change, named, busy: dialog.busy })
        : nothing}
      ${canEnd
        ? chips("And then", "link-end", [null, again], ends ? again : null, (o) => o ?? "Nothing", (o) =>
            o ? startEnd() : { seconds: null, own: false },
          )
        : nothing}
      ${ends && trigger.kind === "value"
        ? ask(
            `${capital(otherSide)}${unit}`,
            end,
            trigger.when === "above" ? { max: begin } : { min: begin },
            (n) => ({ end: n }),
          )
        : nothing}
      ${ends ? choose(delayLabel, [...delays, "own"], isOwn ? "own" : seconds, delayText, pickDelay) : nothing}
      ${isOwn
        ? html`<div class="pair">
            ${ask(
              "How long",
              dialog.amount,
              { min: 1, max: Math.floor(MAX_LINK_DELAY / unitSize), step: 1 },
              (n) => ({ amount: n }),
            )}
            ${choose(
              "Unit",
              LINK_UNITS,
              LINK_UNITS.find(([size]) => size === unitSize),
              ([, name]) => capital(name),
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
      ${dialog.paused ? nothing : alike.map((like) => this._renderSameAutomation(like, false))}
      <p class="hint">${note}</p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy || !command}>
          ${dialog.moves ? "Move" : dialog.links ? "Save" : "Add"}
        </button>
      </div>
    </form>`;
  }
};
