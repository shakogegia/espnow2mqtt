// The list of devices, as a table and as a picture of who connects through whom.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { nothing } from "./lit.js";
import { html } from "./html.js";
import {
  DOCS, SEARCH_FROM, LOW_BATTERY, icon, signal, lossTone, batteryIcon, ago, SORTS, hasNoWayBack, changes, percentText,
} from "./words.js";
import { say, sayMarked } from "./language.js";

export const Devices = (Base) => class extends Base {
  // Devices

  // Lamp 2 comes before Lamp 10
  _compareNames(a, b) {
    return this._name(a).localeCompare(this._name(b), undefined, { numeric: true });
  }

  _byName(devices) {
    return [...devices].sort((a, b) => this._compareNames(a, b));
  }

  _sorted(devices) {
    if (this._sort.by === "name") {
      const byName = this._byName(devices);
      return this._sort.down ? byName.reverse() : byName;
    }
    const value = {
      signal: (d) => this._rssi(d),
      loss: (d) => d.loss,
      battery: (d) => this._battery(d),
      seen: (d) => d.last_seen,
    }[this._sort.by];
    const order = this._sort.down ? -1 : 1;
    // What nobody knows is always at the end
    const compare = (a, b) =>
      (a === null) - (b === null) || (a < b ? -order : a > b ? order : 0);
    return [...devices].sort(
      (a, b) => compare(value(a), value(b)) || this._compareNames(a, b),
    );
  }

  _renderDevices(data) {
    const { devices, bridges } = data;
    if (!devices.length) {
      return this._renderNotice(
        "devices",
        say`No devices yet`,
        say`Pair a device, and it shows up here and under the MQTT integration.`,
        html`${this._renderPairButton(data, "primary")}
          <p>
            Nothing to pair yet?
            <a href="${DOCS}/test-device" target="_blank" rel="noreferrer">Install the test device</a>
            on a second board from your browser, or
            <a href="${DOCS}/devices" target="_blank" rel="noreferrer">make your own</a>.
          </p>`,
      );
    }
    // Without a relay and a second bridge, every device connects in the same way
    const hasPaths = bridges.length > 1 || devices.some((d) => this._via(d));
    const showPaths = hasPaths && this._view === "connections";
    const tab = (view, text) => html`<button
      aria-pressed=${view === (showPaths ? "connections" : "list")}
      @click=${() => (this._view = view)}
    >
      ${text}
    </button>`;
    const tabs = hasPaths
      ? html`<div class="tabs">${tab("list", say`List`)} ${tab("connections", say`Connections`)}</div>`
      : nothing;
    if (showPaths) {
      return html`<section class="card devices">
        <div class="heading"><h2 class="grow">Devices</h2>${tabs}</div>
        ${this._renderConnections(devices, bridges)}
      </section>`;
    }
    // The field goes away with the eighth device, and what was in it must not hide the others
    const query = devices.length >= SEARCH_FROM ? this._query.trim().toLowerCase() : "";
    const found = devices.filter((d) =>
      [this._name(d), d.model, d.mac, this._area(d) ?? ""].some((t) =>
        t.toLowerCase().includes(query),
      ),
    );
    const heading = (by, text) => {
      const active = this._sort.by === by;
      return html`<button
        class="sort ${active ? "active" : ""}"
        aria-pressed=${active}
        @click=${() => (this._sort = { by, down: active && !this._sort.down })}
      >
        ${text}${active ? icon(this._sort.down ? "arrow-down" : "arrow-up") : nothing}
      </button>`;
    };
    return html`<section class="card devices">
      <div class="heading">
        <h2 class="grow">Devices</h2>
        ${devices.length >= SEARCH_FROM
          ? html`<label class="search">
              ${icon("magnify")}
              <input
                type="search"
                placeholder="Search"
                aria-label="Search devices"
                .value=${this._query}
                @input=${(event) => (this._query = event.target.value)}
              />
              </label>
              <label class="sort-by">
                ${icon("sort")}
                <select
                  aria-label="Sort devices"
                  @change=${(event) => {
                    const [by, , down] = SORTS[event.target.selectedIndex];
                    this._sort = { by, down };
                  }}
                >
                  ${SORTS.map(
                    ([by, text]) =>
                      html`<option .selected=${this._sort.by === by}>${sayMarked(text)}</option>`,
                  )}
                </select>
              </label>`
          : nothing}
        ${tabs}
      </div>
      <div class="columns">
        ${heading("name", say`Name`)} ${heading("signal", say`Signal`)} ${heading("loss", say`Packet loss`)}
        ${heading("battery", say`Battery`)} ${heading("seen", say`Last seen`)}
      </div>
      ${found.length
        ? html`<ul>
            ${this._sorted(found).map((d) => this._renderRow(d, bridges.length > 1))}
          </ul>`
        : html`<p class="hint">No device matches “${this._query}”.</p>`}
      ${this._renderUpdateAll(devices)}
    </section>`;
  }

  // If its YAML has more than the device, and no firmware with that waits already
  _isChanged(device) {
    return Boolean(this._data.has_esphome && device.changed_file) && !this._hasUpdate(device);
  }

  // Once for all devices, whether they were changed in ESPHome or could have a newer espnow2mqtt.
  // The page of each one says how it gets that.
  _renderUpdateAll(devices) {
    const older = devices.filter((d) => this._newerVersion(d));
    const changed = devices.filter((d) => this._isChanged(d));
    const all = devices.filter((d) => older.includes(d) || changed.includes(d));
    if (!all.length) return nothing;
    const one = all.length === 1;
    const [name, number] = [this._name(all[0]), all.length];
    const version = this._newest();
    let text = one
      ? say`${name} can get espnow2mqtt ${version}. It works without it.`
      : say`${number} devices can get espnow2mqtt ${version}. They work without it.`;
    if (!older.length) {
      text = one
        ? say`${name} was changed in ESPHome.`
        : say`${number} devices were changed in ESPHome.`;
    } else if (changed.length) {
      text = one
        ? say`${name} can get your changes from ESPHome and espnow2mqtt ${version}.`
        : say`${number} devices can get your changes from ESPHome and espnow2mqtt ${version}.`;
    }
    const { ready, waiting, cable, elsewhere } = this._toBuild(all);
    // How to update matters only for what the button leaves out
    const [page, link] = cable.length || elsewhere.length
      ? ["updates#new-version", say`Show how`]
      : ["changelog", say`What's new`];
    return html`<div class="version">
      <p class="hint grow">
        ${text}
        ${older.length
          ? html`<a href="${DOCS}/${page}" target="_blank" rel="noreferrer">${link}</a>`
          : nothing}
      </p>
      ${ready.length || waiting.length
        ? html`<button
            ?disabled=${!ready.length}
            @click=${() => (this._dialog = { kind: "build" })}
          >
            ${one ? say`Update it` : say`Update them`}
          </button>`
        : nothing}
    </div>`;
  }

  // Which of these devices ESPHome can build for now, which ones are not ready for that, which ones
  // it doesn't have, such as those from Arduino, and which ones need a cable
  _toBuild(devices) {
    const groups = { ready: [], waiting: [], elsewhere: [], cable: [] };
    for (const device of this._byName(devices)) {
      const takes = this._data.has_esphome && this._data.firmware_key && device.update;
      const busy = device.build?.running || device.update?.in_progress;
      const online = this._bridge(device.bridge)?.online;
      const group = device.not_in_esphome ? "elsewhere" : busy || !online ? "waiting" : "ready";
      groups[takes ? group : "cable"].push(device);
    }
    return groups;
  }

  // Builds for all devices that were changed in ESPHome or have an older version of espnow2mqtt
  _renderBuildAll(dialog) {
    const { devices } = this._data;
    const { ready, cable, elsewhere } = this._toBuild(
      devices.filter((d) => this._isChanged(d) || this._newerVersion(d)),
    );
    const version = this._newest();
    const changed = ready.some((d) => this._isChanged(d));
    const older = ready.some((d) => this._newerVersion(d));
    // For the devices of a list in which not all get the same
    const line = (device) => {
      const name = this._name(device);
      if (!changed || !older) return name;
      if (!this._newerVersion(device)) return say`${name}: your changes`;
      return this._isChanged(device)
        ? say`${name}: your changes and espnow2mqtt ${version}`
        : say`${name}: espnow2mqtt ${version}`;
    };
    const names = (devices) => devices.map((d) => this._name(d)).join(", ");
    const risky = ready.filter(hasNoWayBack);
    const start = async () => {
      const calls = ready.map((d) =>
        this._call("build", { mac: d.mac, version: this._newerVersion(d) }),
      );
      const failed = (await Promise.allSettled(calls)).find((c) => c.status === "rejected");
      if (failed) throw failed.reason;
    };
    let title = say`Update to espnow2mqtt ${version}`;
    if (changed) {
      title = ready.length === 1 ? say`Update ${names(ready)}` : say`Update ${ready.length} devices`;
    }
    return html`
      <h2 id="dialog-title">${title}</h2>
      <p>
        ${this._bridgeFirst(older ? ready : [])}
        ESPHome builds new firmware for these, and the bridge sends it to them:
      </p>
      <ul class="names">
        ${ready.map((d) => html`<li>${line(d)}</li>`)}
      </ul>
      <p>
        Each build can take several minutes. It uses the YAML as it is now, with your latest
        changes. You can close this page.
      </p>
      ${elsewhere.length
        ? html`<p>
            ESPHome doesn't have these, so build them as before and choose the file on their pages:
            ${names(elsewhere)}.
          </p>`
        : nothing}
      ${cable.length
        ? html`<p>You can update these only over USB: ${names(cable)}.</p>`
        : nothing}
      ${risky.length ? this._renderRisk(risky, ready.length > risky.length) : nothing}
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class=${risky.length ? "danger" : "primary"}
          ?disabled=${dialog.busy || !ready.length}
          @click=${() => this._run(start)}
        >
          ${risky.length ? say`Install from ESPHome anyway` : say`Install from ESPHome`}
        </button>
      </div>
    `;
  }

  // Under each bridge, the devices by the way of their latest packet. A relay's own packets can
  // take another way than the ones that it passes on, so it stands for itself and for that way.
  _renderConnections(devices, bridges) {
    const reasons = new Set(
      devices
        .filter((d) => this._via(d) && this._rssi(d) === null)
        .map((d) => this._whyNoSignal(d, true)),
    );
    const nodes = (found) => found.map((d) => html`<li>${this._renderNode(d)}</li>`);
    return html`<div class="tree">
        ${bridges.map((bridge) => {
          const own = this._byName(devices.filter((d) => d.bridge === bridge.name));
          const ways = new Map();
          for (const device of own) {
            const way = this._viaText(device) ?? "";
            ways.set(way, [...(ways.get(way) ?? []), device]);
          }
          const direct = ways.get("") ?? [];
          ways.delete("");
          const known = this._data.mqtt_connected; // without the broker, nobody knows
          return html`<div class="root">
              <span class="tint ${bridge.online ? "good" : known ? "bad" : ""}">${icon("access-point")}</span>
              <strong class="grow">${this._bridgeName(bridge)}</strong>
              ${bridge.online || !known ? nothing : html`<small>Offline</small>`}
            </div>
            <ul>
              ${nodes(direct)}
              ${[...ways].map(
                ([way, behind]) => html`<li>
                  <span class="row way">Through ${way}</span>
                  <ul>
                    ${nodes(behind)}
                  </ul>
                </li>`,
              )}
            </ul>`;
        })}
      </div>
      ${[...reasons].map((reason) => html`<p class="hint">${reason}</p>`)}`;
  }

  _renderNode(device) {
    return this._renderDevicePath(
      device,
      html`<span class="grow name"><strong>${this._name(device)}</strong></span>
        ${this._isQuiet(device)
          ? html`<span class="seen warn">
              ${icon("alert-outline")}${ago(device.last_seen, this._now)}
            </span>`
          : html`<span class="signal">${this._renderSignal(device)}</span>`}`,
    );
  }

  _renderRow(device, showBridge) {
    const battery = this._battery(device);
    const bridge = showBridge && this._bridge(device.bridge);
    const about = [
      device.model,
      this._area(device),
      bridge && this._bridgeName(bridge),
    ];
    const via = this._via(device);
    return html`<li>
      ${this._renderDevicePath(
        device,
        html`<span class="name">
          <strong>${this._name(device)}</strong>
          <small>${about.filter(Boolean).join(" · ")}</small>
          ${device.build
            ? html`<small class=${device.build.running ? "new" : "bad"}>
                ${this._buildHint(device.build)}
              </small>`
            : this._hasUpdate(device)
              ? html`<small class="new">${this._firmwareHint(device)}</small>`
              : device.changed_file
                ? html`<small class="new">Update available</small>`
                : nothing}
        </span>
        <span class="signal">
          ${this._renderSignal(device)}
          ${via
            ? html`<small title=${this._rssi(device) === null ? this._whyNoSignal(device) : this._signalPlace(device)}
                >via ${this._viaText(device)}</small
              >`
            : nothing}
        </span>
        <span class="loss ${lossTone(device.loss)}">
          ${device.loss === null
            ? html`<span class="unknown">${device.rssi === null ? "" : say`Measuring`}</span>`
            : html`${percentText(device.loss)}<span class="unit"> lost</span>`}
        </span>
        <span class="battery ${battery !== null && battery < LOW_BATTERY ? "bad" : ""}">
          ${battery === null ? "" : html`${icon(batteryIcon(battery))}${percentText(battery)}`}
        </span>
        <span class="seen ${this._isQuiet(device) ? "warn" : ""}">
          ${this._isQuiet(device) ? icon("alert-outline") : nothing}${ago(
            device.last_seen,
            this._now,
          )}
        </span>`,
      )}
    </li>`;
  }

  _signalPlace(device) {
    const relay = this._nextRelay(device);
    return relay ? say`Its signal at ${relay}` : say`Its signal at the first relay`;
  }

  _renderSignal(device) {
    const rssi = this._rssi(device);
    if (rssi === null) {
      return this._via(device) ? nothing : html`<span class="unknown">Unknown</span>`;
    }
    const { bars, word, tone } = signal(rssi);
    return html`<span class="level">
      <span class="bars ${tone}" role="img" aria-label=${word}>
        ${[1, 2, 3, 4].map(
          (n) => html`<i class=${n <= bars ? "on" : ""} style="height: ${n * 25}%"></i>`,
        )}
      </span>
      <span class="dbm">${rssi} dBm</span>
    </span>`;
  }
};
