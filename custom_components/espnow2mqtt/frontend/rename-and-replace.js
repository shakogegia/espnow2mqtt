// The dialogs that rename, replace, forget and remove devices and bridges.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { html, nothing } from "./lit.js";
import { HOME, DOCS, macWithColons, SETTINGS, ESPHOME_SETTINGS, changes } from "./words.js";

export const RenameAndReplace = (Base) => class extends Base {
  // The other dialogs

  _dialogDevice(dialog) {
    return this._data.devices.find((d) => d.mac === dialog.mac);
  }

  _openRename(id, name, ownName) {
    this._dialog = { kind: "rename", id, name, ownName };
  }

  // What the user changed in the fields for the name and the area.
  // Without a name, or with its own one, the device keeps the name from its firmware.
  _deviceChanges(id, shownName, ownName) {
    const name = this.renderRoot.querySelector("#name")?.value.trim();
    const area = this.renderRoot.querySelector("#area")?.value;
    return {
      ...(name !== undefined &&
        name !== shownName && { name_by_user: name && name !== ownName ? name : null }),
      ...(area !== undefined && area !== this._areaId(id) && { area_id: area || null }),
    };
  }

  async _saveDevice(id, changes) {
    if (!Object.keys(changes).length) return;
    await this.hass.callWS({ type: "config/device_registry/update", device_id: id, ...changes });
  }

  _areaId(id) {
    return this.hass.devices[id]?.area_id ?? "";
  }

  _renderArea(id) {
    const areas = Object.values(this.hass.areas).sort((a, b) => a.name.localeCompare(b.name));
    if (!areas.length) return nothing;
    const chosen = this._areaId(id);
    return html`<label class="field">
      <span>Area</span>
      <select id="area">
        <option value="" .selected=${!chosen}>No area</option>
        ${areas.map(
          (area) =>
            html`<option value=${area.area_id} .selected=${area.area_id === chosen}>
              ${area.name}
            </option>`,
        )}
      </select>
    </label>`;
  }

  _renderRename(dialog) {
    const save = (event) => {
      event.preventDefault();
      const changes = this._deviceChanges(dialog.id, dialog.name, dialog.ownName);
      this._run(async () => {
        await this._saveDevice(dialog.id, changes);
        return undefined;
      });
    };
    return html`<form @submit=${save}>
      <h2 id="dialog-title">Edit ${dialog.name}</h2>
      <label class="field">
        <span>Name</span>
        <input id="name" .defaultValue=${dialog.name} placeholder=${dialog.ownName} autofocus />
      </label>
      <p class="hint">Leave it empty to use its own name, ${dialog.ownName}.</p>
      ${this._renderArea(dialog.id)}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button type="button" class="text" @click=${() => this._close()}>Cancel</button>
        <button class="primary" ?disabled=${dialog.busy}>Save</button>
      </div>
    </form>`;
  }

  _renderReplaceOld(dialog) {
    const before = dialog.done ?? this._dialogDevice(dialog)?.before;
    if (!before) return this._renderGone();
    if (dialog.done) return this._renderDeleteOld(before);
    const { name } = before;
    return html`
      <h2 id="dialog-title">Replace the old ${name}?</h2>
      ${this._renderTakenOver(before)}
      <p>
        Then you delete the old device under ESPHome, and this one takes over as soon as it is gone.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="primary"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              await this._call("keep_entities", { mac: dialog.mac });
              return { done: before };
            })}
        >
          ${dialog.busy ? "Replacing" : "Replace"}
        </button>
      </div>
    `;
  }

  // What the user has to do after a device was replaced
  _renderReplaced({ users }) {
    return html`
      <h2 id="dialog-title">The old device is replaced</h2>
      <p>These use the device itself and not its entities. Open them and choose the device again:</p>
      <ul class="names">
        ${users.map((user) => html`<li>${user}</li>`)}
      </ul>
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Done</button>
      </div>
    `;
  }

  // What the user has to do so that a device replaces the one that it was on Wi-Fi. Only they
  // remove what ESPHome's integration has.
  _renderDeleteOld({ name, users }) {
    return html`
      <h2 id="dialog-title">Now delete the old ${name}</h2>
      <p>
        Open
        <a href=${ESPHOME_SETTINGS} @click=${(event) => this._link(event, ESPHOME_SETTINGS)}>ESPHome</a>
        under Settings > Devices & services, and delete ${name} there. This device takes over as
        soon as the old one is gone. You can't undo this.
      </p>
      ${users.length
        ? html`<p>
              These use the device itself and not its entities. Open them afterwards and choose the
              device again:
            </p>
            <ul class="names">
              ${users.map((user) => html`<li>${user}</li>`)}
            </ul>`
        : nothing}
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Done</button>
      </div>
    `;
  }

  // What one device gets from another
  _renderTakenOver({ kept, gone, users }) {
    return html`
      ${kept.length
        ? html`<p>
            ${kept.length === 1
              ? "One entity takes over the old ID, with its history and settings:"
              : `${kept.length} entities take over the old IDs, with their history and settings:`}
          </p>
          <ul class="names">
            ${kept.map((id) => html`<li>${id}</li>`)}
          </ul>`
        : html`<p>None of its entities has the same name as before, so they all stay as they are.</p>`}
      <p>The device also gets the old name, area and labels.</p>
      ${gone.length
        ? html`<p>Nothing takes the place of these, so they go away: ${gone.join(", ")}.</p>`
        : nothing}
      ${users.length
        ? html`<p>
            These use the device itself and not its entities. Choose the device in them again
            afterwards: ${users.join(", ")}.
          </p>`
        : nothing}
    `;
  }

  // One with the same firmware is the first choice
  _openReplaceDevice(mac, by) {
    const old = this._data.devices.find((d) => d.mac === mac);
    const twins = this._data.devices.filter((d) => d.mac !== mac && d.name === old.name);
    this._dialog = { kind: "replace-device", old };
    this._chooseReplacement(by ?? (twins.length === 1 ? twins[0].mac : ""));
  }

  async _chooseReplacement(by) {
    const opened = this._closed;
    const { old } = this._dialog;
    this._dialog = { kind: "replace-device", old, by };
    if (!by) return;
    let next;
    try {
      next = { before: await this._call("replacement", { mac: old.mac, by }) };
    } catch (error) {
      next = { error: error.message };
    }
    if (this._closed !== opened || this._dialog?.by !== by) return;
    this._dialog = { ...this._dialog, ...next };
  }

  _renderReplaceDevice(dialog) {
    const { old, by, before } = dialog;
    if (dialog.done) return this._renderReplaced(before);
    const { devices } = this._data;
    // It goes away while this is busy
    if (!dialog.busy && !devices.some((d) => d.mac === old.mac)) return this._renderGone();
    const others = devices
      .filter((d) => d.mac !== old.mac)
      .sort((a, b) => this._compareNames(a, b));
    // Two boards with the same firmware have the same name
    const label = (d) =>
      others.some((other) => other !== d && this._name(other) === this._name(d)) ||
      this._name(d) === this._name(old)
        ? `${this._name(d)} (${macWithColons(d.mac)})`
        : this._name(d);
    return html`
      <h2 id="dialog-title">Replace ${this._name(old)}</h2>
      <p>
        If its board broke, another one can take its place. Install the same firmware on it and pair
        it, and then choose it here.
      </p>
      ${others.length
        ? html`<label class="field">
            <span>New device</span>
            <select
              id="replacement"
              ?disabled=${dialog.busy}
              @change=${(event) => this._chooseReplacement(event.target.value)}
            >
              <option value="" .selected=${!by}>Choose</option>
              ${others.map(
                (d) => html`<option value=${d.mac} .selected=${d.mac === by}>${label(d)}</option>`,
              )}
            </select>
          </label>`
        : nothing}
      ${before
        ? html`${this._renderTakenOver(before)}
            <p>
              The bridge forgets the old one, ${macWithColons(old.mac)}. You can't undo this.
            </p>`
        : nothing}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="primary"
          ?disabled=${dialog.busy || !before}
          @click=${() =>
            this._run(async () => {
              await this._call("replace_device", { mac: old.mac, by });
              this._go(`${HOME}/device/${by}`);
              return before.users.length ? { done: true } : undefined;
            })}
        >
          ${dialog.busy ? "Replacing" : "Replace"}
        </button>
      </div>
    `;
  }

  _renderForget(dialog) {
    const device = this._dialogDevice(dialog);
    if (!device) return this._renderGone();
    const name = this._name(device);
    const closed = this._closed;
    const leave = () => {
      if (this._closed !== closed) return;
      this._close();
      this._go(HOME);
    };
    const online = this._bridge(device.bridge)?.online;
    if (dialog.phase === "unconfirmed" || !online) {
      return html`
        <h2 id="dialog-title">Remove ${name} from Home Assistant?</h2>
        <p>
          ${online
            ? "The bridge didn't confirm that it forgot the device. It may not know the device any more."
            : "The bridge is offline, so it can't forget the device now."}
          You can remove the device from Home Assistant only. If the bridge still knows it, the
          device comes back when the bridge reconnects.
        </p>
        ${this._renderDialogError(dialog)}
        <div class="buttons">
          <button class="text" @click=${() => this._close()}>Cancel</button>
          <button
            class="danger"
            ?disabled=${dialog.busy}
            @click=${() =>
              this._run(async () => {
                await this._call("remove_device", { mac: device.mac });
                leave();
              })}
          >
            Remove
          </button>
        </div>
      `;
    }
    return html`
      <h2 id="dialog-title">Forget ${name}?</h2>
      <p>
        The bridge deletes the device's key, and its entities leave Home Assistant. To use the
        device again, you have to pair it again.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="danger"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              const { confirmed } = await this._call("forget", { mac: device.mac });
              if (!confirmed) return { phase: "unconfirmed" };
              leave();
              return undefined;
            })}
        >
          ${dialog.busy ? "Forgetting" : "Forget"}
        </button>
      </div>
    `;
  }

  _renderRemoveBridge(dialog) {
    const bridge = this._bridge(dialog.bridge);
    if (!bridge) return this._renderGone();
    return html`
      <h2 id="dialog-title">Remove ${this._bridgeName(bridge)}?</h2>
      <p>
        Do this if you no longer use this bridge. If it connects again, it comes back by itself.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="danger"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              await this._call("remove_bridge", { name: bridge.name });
              return undefined;
            })}
        >
          Remove
        </button>
      </div>
    `;
  }

  _renderReturned(restore) {
    const [title, text] = this._return(restore);
    return html`
      <h2 id="dialog-title">${title}</h2>
      <p role="status">${text} ${restore.done_at ? nothing : "You don't have to pair them."}</p>
      <div class="buttons">
        <button class="primary" @click=${() => this._close()}>Done</button>
      </div>
    `;
  }

  // It follows what happens, so it can stay open until the devices are back
  _renderReplace(dialog) {
    const bridge = this._bridge(dialog.bridge);
    if (!bridge) return this._renderGone();
    // One that still works is on until the user unplugs it
    const waits = dialog.works && bridge.online && bridge.mac === dialog.mac;
    if (bridge.online && !waits && this._showsReturn(bridge)) return this._renderReturned(bridge.restore);
    const close = html`<div class="buttons">
      <button class="primary" @click=${() => this._close()}>Done</button>
    </div>`;
    if (bridge.online && !waits && bridge.mac === dialog.mac) {
      return html`<h2 id="dialog-title">The bridge is back</h2>
        <p>It is online again, so you don't have to replace it.</p>
        ${close}`;
    }
    if (bridge.online && !waits) {
      return html`<h2 id="dialog-title">The new bridge is connected</h2>
        <p role="status">
          ${this._hasBackup(bridge) || bridge.backup_state === "none"
            ? "It takes the devices from the backup, which takes about a minute."
            : "It looks for the backup of your devices. Its card says if something is missing."}
        </p>
        ${close}`;
    }
    const usb = this._usb(bridge) || bridge.port;
    const found = this._newBridges();
    const path = usb ? SETTINGS : "/config/integrations/dashboard";
    const others = this._data.bridges.some((b) => b.online && b.can_take_over);
    return html`
      <h2 id="dialog-title">Replace ${this._bridgeName(bridge)}</h2>
      <ol class="steps">
        <li>
          Unplug the old bridge, and don't use it as a bridge again.
          ${dialog.works
            ? html`<span role="status">
                ${bridge.online ? "It is still on. This window shows when it is off." : "It is off now."}
              </span>`
            : nothing}
        </li>
        <li>
          <a href="${DOCS}/flash" target="_blank" rel="noreferrer">Install the bridge</a> on another
          ESP32. If you made the old one with your own YAML, use the same file.
        </li>
        <li>
          ${usb
            ? "Plug it into the computer with Home Assistant, and select its port. If the port has the same name as before, there is nothing to select."
            : found.length
              ? html`Home Assistant has found <strong>${found.map(({ name }) => name).join(", ")}</strong>.`
              : "Add it when Home Assistant finds it. This window shows when it does."}
          ${usb || found.length
            ? html`<a href=${path} @click=${(event) => this._link(event, path)}>
                ${usb ? "Select the port" : "Add"}
              </a>`
            : nothing}
        </li>
        <li>
          ${this._hasBackup(bridge)
            ? "Wait about a minute. Its devices come back by themselves, and you don't have to pair them."
            : "Pair the devices again, because this bridge has no backup. They keep their names."}
        </li>
      </ol>
      ${others && this._hasBackup(bridge)
        ? html`<p class="hint">
            Did you already pair a device with the new bridge? Remove that device here first. The new
            bridge can then get the others, and you pair the removed one again.
          </p>`
        : nothing}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Close</button>
      </div>
    `;
  }

  _renderTakeOver(dialog) {
    if (dialog.phase === "started") {
      const bridge = this._bridge(dialog.old);
      if (bridge?.online && this._showsReturn(bridge)) return this._renderReturned(bridge.restore);
      return html`
        <h2 id="dialog-title">The new bridge restarts</h2>
        <p>
          It takes the devices from the backup, which takes about a minute. The devices find it by
          themselves, a sleeping one when it next wakes. You don't have to pair them.
        </p>
        <div class="buttons">
          <button class="primary" @click=${() => this._close()}>Done</button>
        </div>
      `;
    }
    const old = this._bridge(dialog.old);
    const found = old && !old.online ? this._successors(old) : [];
    const successor = found.find((b) => b.name === dialog.bridge) ?? found[0];
    if (!successor) return this._renderGone();
    return html`
      <h2 id="dialog-title">Replace ${this._bridgeName(old)}?</h2>
      ${found.length > 1
        ? html`<label class="field">
            <span>New bridge</span>
            <select
              ?disabled=${dialog.busy}
              @change=${(e) => (this._dialog = { ...dialog, bridge: e.target.value })}
            >
              ${found.map(
                (b) =>
                  html`<option value=${b.name} .selected=${b === successor}>
                    ${this._bridgeName(b)}
                  </option>`,
              )}
            </select>
          </label>`
        : nothing}
      <p>
        ${this._bridgeName(successor)} gets its devices. The old bridge must stay off. If you turn it
        on again later, it starts without devices.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="primary"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              await this._call("take_over", { bridge: successor.name, old: old.name });
              return { phase: "started" };
            })}
        >
          Replace
        </button>
      </div>
    `;
  }
};
