// Moving a device to another bridge. The bridges pass its key on, so nobody pairs it again.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import { signal } from "./words.js";
import { say, listOf } from "./language.js";

export const Move = (Base) => class extends Base {
  // Why a device can't move to a bridge now
  _moveObstacle(bridge) {
    const { moves, devices, max_devices: most } = bridge.health;
    if (!bridge.online) return "offline";
    if (!moves) return "update";
    if (bridge.backup_state === "unreadable") return "key";
    return most && devices >= most ? "full" : "";
  }

  _bridgeInList(bridge) {
    const name = this._bridgeName(bridge);
    return {
      offline: say`${name} (offline)`,
      update: say`${name} (needs its update)`,
      key: say`${name} (needs its backup key)`,
      full: say`${name} (full)`,
    }[this._moveObstacle(bridge)] ?? name;
  }

  _openMove({ mac, bridge: from }) {
    const others = this._data.bridges.filter((b) => b.name !== from);
    const to = others.find((b) => !this._moveObstacle(b)) ?? others[0];
    this._dialog = { kind: "move", mac, from, to: to.name };
  }

  // What somebody should know before they move it
  _moveNotes(device, from, to) {
    const behind = this._data.devices.filter((d) => [d.relay, d.first_relay].includes(device.mac));
    const partners = from.links
      .filter((link) => !link.paused && [link.source, link.target].includes(device.mac))
      .map((link) => (link.source === device.mac ? link.target : link.source));
    const left = this._data.devices.filter(
      (d) => d !== device && d.bridge !== to.name && partners.includes(d.mac),
    );
    return [
      !device.awake && say`It sleeps, so it uses the new bridge after it next wakes.`,
      behind.length === 1 &&
        say`1 device reaches ${this._bridgeName(from)} through it, and will look for another way.`,
      behind.length > 1 &&
        say`${behind.length} devices reach ${this._bridgeName(from)} through it, and will look for another way.`,
      left.length &&
        say`Its direct control with ${listOf(this._byName(left).map((d) => this._name(d)))} stops until both have the same bridge.`,
    ].filter(Boolean);
  }

  _renderMove(dialog) {
    const device = this._dialogDevice(dialog);
    const from = this._bridge(dialog.from);
    const to = this._bridge(dialog.to);
    if (!device || !from || !to) return this._renderGone();
    if (dialog.moved) return this._renderMoved(device, from, to);
    const others = this._data.bridges.filter((b) => b !== from);
    const own = !from.online ? "offline" : from.health.moves ? "" : "update";
    const canMove = !own && !this._moveObstacle(to);
    const save = (event) => {
      event.preventDefault();
      this._run(async () => {
        await this._call("move_device", { mac: device.mac, bridge: to.name });
        return { moved: true };
      });
    };
    let hint = say`If it doesn't reach the new bridge, it goes back by itself.`;
    if (own === "offline") {
      hint = say`${this._bridgeName(from)} is offline, and only that bridge can pass the device on. Turn it on first, or pair the device with the other bridge.`;
    } else if (own) {
      hint = say`${this._bridgeName(from)} needs a newer version for this. Install its update first.`;
    } else if (!canMove) {
      hint = {
        offline: say`${this._bridgeName(to)} is offline.`,
        full: say`${this._bridgeName(to)} has no room for another device.`,
        key: say`${this._bridgeName(to)} found a backup of earlier devices that it can't open. Enter the key of that backup on its page first.`,
      }[this._moveObstacle(to)] ?? say`${this._bridgeName(to)} needs a newer version for this. Install its update first.`;
    }
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Move ${this._name(device)}</h2>
      <p>
        You don't have to pair it again. Its entities, its history and what it may do stay the same.
      </p>
      <label class="field">
        <span>New bridge</span>
        <select
          id="new-bridge"
          ?disabled=${dialog.busy || own}
          autofocus
          @change=${(event) => (this._dialog = { ...dialog, to: event.target.value, error: undefined })}
        >
          ${others.map(
            (b) => html`<option value=${b.name} .selected=${b === to}>${this._bridgeInList(b)}</option>`,
          )}
        </select>
      </label>
      ${canMove ? this._moveNotes(device, from, to).map((note) => html`<p class="hint">${note}</p>`) : nothing}
      <p class="hint">${hint}</p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy || !canMove}>${dialog.busy ? say`Moving` : say`Move`}</button>
      </div>
    </form>`;
  }

  // It follows what happens, so it can stay open until the new bridge hears the device
  _renderMoved(device, from, to) {
    const name = this._name(device);
    const [old, now] = [from, to].map((b) => this._bridgeName(b));
    let title = say`${name} moved to ${now}`;
    let text;
    if (device.bridge !== to.name) {
      title = say`${name} is back at ${this._bridgeName(this._bridge(device.bridge))}`;
      text = say`It didn't reach ${now}. Put it closer to that bridge, or put a relay in between, and then move it again.`;
    } else if (device.route) {
      const rssi = this._rssi(device);
      const via = this._viaText(device);
      text = via ? say`${now} hears it through ${via}.` : say`${now} hears it.`;
      if (rssi !== null) text += ` ${say`The signal is ${signal(rssi).word.toLowerCase()}, ${rssi} dBm.`}`;
    } else if (device.awake) {
      text = say`${now} waits for its first report, which can take a minute. If the device doesn't reach that bridge, it goes back to ${old}.`;
    } else {
      text = say`The device sleeps, and uses ${now} after it next wakes. If it doesn't reach that bridge, it goes back to ${old}.`;
    }
    return html`
      <h2 id="dialog-title">${title}</h2>
      <p role="status">${text}</p>
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Done</button>
      </div>
    `;
  }
};
