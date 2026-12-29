// The card of a bridge on the first page, with its backup and what to do when it is gone.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { html, nothing } from "./lit.js";
import {
  DOCS, RECONNECT_MS, SHORT_BREAK_MS, RETURN_MS, RETURNED_MS, MISSING_NAMES, RESTART_MS, icon, number, signal, duration,
  capital, count, clock, SETTINGS,
} from "./words.js";

export const Bridge = (Base) => class extends Base {
  // How Home Assistant reaches the bridge, if it is on a USB cable
  _usb(bridge) {
    return this._data.usb?.find(({ mac }) => mac === bridge.mac);
  }

  // Its entity in ESPHome's integration needs no MQTT
  _missesOnlyMqtt(bridge) {
    if (this._usb(bridge)) return false;
    const state = this.hass.states[bridge.update_entity]?.state;
    const reachable = state !== undefined && state !== "unavailable";
    const waited = this._now - Date.parse(bridge.since) > RECONNECT_MS;
    return this._data.mqtt_connected && reachable && waited;
  }

  // Nothing to worry about yet. After a restart of Home Assistant, "since" is too late
  _isShortBreak(bridge) {
    const since = Date.parse(bridge.offline_since ?? bridge.since);
    return !bridge.online && !this._usb(bridge) && this._now - since < SHORT_BREAK_MS;
  }

  _restartsWithUpdate(bridge) {
    return !bridge.online && Date.now() - (this._bridgesUpdating?.[bridge.name] ?? 0) < RESTART_MS;
  }

  _secondsLeft(bridge) {
    const { ends_in: endsIn } = bridge.pairing;
    if (endsIn === null) return null;
    return Math.max(0, Math.round(endsIn - (this._now - this._received) / 1000));
  }

  _renderBridge(bridge) {
    const count = this._deviceCount(bridge);
    // The rest is only true while the bridge is there to say it
    const health = bridge.online ? bridge.health : { version: bridge.health.version };
    const wifi = number(health.wifi_rssi);
    const facts = [
      ["Devices", health.max_devices ? `${count} of ${health.max_devices}` : count],
      ["Wi-Fi signal", wifi !== null && `${signal(wifi).word}, ${wifi} dBm`],
      ["Connection", bridge.port && "USB"],
      ["Channel", health.channel],
      ["Long Range mode", health.long_range && "On"],
      ["Transmit power", health.low_power && "Low, so its range is shorter"],
      ["Running for", number(health.uptime) !== null && capital(duration(health.uptime))],
      ["Free memory", number(health.free_heap) !== null && `${Math.round(health.free_heap / 1024)} KB`],
      ["Firmware", health.version],
      ["Backup", bridge.online && bridge.backup],
    ].filter(([, value]) => value || value === 0);
    const left = this._secondsLeft(bridge);
    const restarts = this._restartsWithUpdate(bridge) || this._isShortBreak(bridge);
    // Without the broker, nobody knows how the bridge is, and a new one wouldn't help
    const unknown = !this._data.mqtt_connected;
    const tone = bridge.online ? "good" : unknown || restarts ? "idle" : "bad";
    const since = bridge.offline_since && (this._now - Date.parse(bridge.offline_since)) / 1000;
    const gone = since > 0 && !restarts ? ` for ${duration(since)}` : "";
    const status = bridge.online ? "Online" : unknown ? "Waiting for MQTT" : `Offline${gone}`;
    return html`<section class="card bridge">
      <div class="heading">
        <span class="badge ${tone}">${icon("access-point")}</span>
        <div class="grow">
          <h2>${this._bridgeName(bridge)}</h2>
          <p class="status">
            <span class="dot ${tone}"></span>
            ${status}
          </p>
        </div>
        ${bridge.device_id
          ? html`${this._renderIconButton("pencil-outline", "Edit", () =>
                this._openRename(bridge.device_id, this._bridgeOwnName(bridge), bridge.title),
              )}
              ${this._renderDeviceLink(bridge.device_id)}`
          : nothing}
      </div>
      ${this._renderBridgeUpdate(bridge)}
      ${bridge.online || unknown || this._restartsWithUpdate(bridge)
        ? nothing
        : this._renderOffline(bridge, count)}
      ${this._renderBackup(bridge, count)}
      ${bridge.pairing.status === "open"
        ? html`<button class="pairing" @click=${() => this._openPairing(bridge.name)}>
            ${icon("link-variant")}
            <span>Looking for a new device</span>
            ${left === null ? nothing : html`<span class="time">${clock(left)}</span>`}
          </button>`
        : nothing}
      <dl class="facts ${facts.length < 4 ? "few" : ""}">
        ${facts.map(([term, value]) => html`<div><dt>${term}</dt><dd>${value}</dd></div>`)}
      </dl>
      ${this._settings(bridge).length
        ? html`<div class="buttons">
            <button
              class="text"
              @click=${() => (this._dialog = { kind: "settings", bridge: bridge.name })}
            >
              Settings
            </button>
          </div>`
        : nothing}
    </section>`;
  }

  _renderOffline(bridge, devices) {
    if (this._isShortBreak(bridge)) {
      return html`<p class="hint">It may only be restarting, which takes about a minute.</p>`;
    }
    if (this._missesOnlyMqtt(bridge)) {
      return this._renderOffer(
        "The bridge can't connect to MQTT",
        "It has power and Wi-Fi. If the login or the address of your MQTT broker has changed, the bridge needs the new one.",
        html`<button
          class="primary"
          @click=${() => (this._dialog = { kind: "connect", bridge: bridge.name })}
        >
          Connect
        </button>`,
      );
    }
    const usb = this._usb(bridge);
    const advice = usb
      ? this._usbProblem(usb)
      : "Check its power and Wi-Fi. It can help to unplug it for a moment.";
    if (!devices) {
      return this._renderOffer(
        "No device uses this bridge",
        advice,
        html`<button @click=${() => (this._dialog = { kind: "remove-bridge", bridge: bridge.name })}>
          Remove
        </button>`,
      );
    }
    const [successor] = this._successors(bridge);
    return html`${this._renderOffer(
      `${count(devices, "device")} can't report until the bridge is back`,
      html`${advice}
      ${successor
        ? nothing
        : this._hasBackup(bridge)
          ? "If it is broken, a new bridge gets its devices back from the backup."
          : "If it is broken, you need a new one."}`,
      successor
        ? nothing
        : html`<button
            @click=${() => this._openReplaceBridge(bridge)}
          >
            Replace
          </button>`,
    )}
    ${successor
      ? this._renderOffer(
          "Do you want to replace this bridge?",
          `${this._bridgeName(successor)} is new and can take over its ${count(devices, "device")}.`,
          html`<button
            class="primary"
            @click=${() =>
              (this._dialog = { kind: "take-over", old: bridge.name, bridge: successor.name })}
          >
            Replace
          </button>`,
        )
      : nothing}`;
  }

  _renderOffer(title, text, action = nothing) {
    return html`<div class="offer">
      <p>
        <strong>${title}</strong>
        <span class="secondary">${text}</span>
      </p>
      ${action}
    </div>`;
  }

  _hasBackup(bridge) {
    return bridge.backup_state === "on";
  }

  // The devices that a new bridge has from the backup of an earlier one
  _renderReturn({ restore }) {
    const [title, text] = this._return(restore);
    return this._renderOffer(title, text);
  }

  _return({ missing, done_at: done }) {
    if (done) return ["All devices are back", "The new bridge has taken over."];
    const names = missing.map((mac) => this._data.devices.find((d) => d.mac === mac)).map((d) => this._name(d));
    const shown = names.slice(0, MISSING_NAMES).join(", ");
    const more = names.length - MISSING_NAMES;
    return [
      `${names.length === 1 ? "1 device isn't" : `${names.length} devices aren't`} back yet`,
      `${shown}${more > 0 ? ` and ${more} more` : ""}. They find the new bridge by themselves. One that sleeps does it when it next wakes.`,
    ];
  }

  _showsReturn({ restore }) {
    if (!restore) return false;
    const { at, done_at: done } = restore;
    // After that, a device that stays away is listed as silent
    return this._now - Date.parse(done ?? at) < (done ? RETURNED_MS : RETURN_MS);
  }

  _renderConnect(dialog) {
    if (dialog.phase === "started") {
      return html`
        <h2 id="dialog-title">The login works</h2>
        <p>The bridge restarts with it and is back in about a minute.</p>
        <div class="buttons">
          <button class="primary" @click=${() => this._close()}>Done</button>
        </div>
      `;
    }
    if (!this._data.has_mqtt_login) {
      return html`
        <h2 id="dialog-title">Enter the MQTT login first</h2>
        <p>
          Home Assistant has no MQTT login for your bridges yet. Open the settings of ESP-NOW, select
          <strong>Reconfigure</strong> in the menu with the three dots, and enter the broker and a
          login for the bridge. Then come back here.
        </p>
        <div class="buttons">
          <button class="text" @click=${() => this._close()}>Close</button>
          <button class="primary" @click=${() => this._go(SETTINGS)}>Open the settings</button>
        </div>
      `;
    }
    return html`
      <h2 id="dialog-title">Connect the bridge to MQTT?</h2>
      <p>
        Home Assistant gives the bridge the MQTT login that you entered for your bridges. The bridge
        tries it first, and keeps it only if it works.
      </p>
      ${this._renderDialogError(dialog)}
      <div class="buttons">
        <button class="text" @click=${() => this._close()}>Cancel</button>
        <button
          class="primary"
          ?disabled=${dialog.busy}
          @click=${() =>
            this._run(async () => {
              await this._call("connect_bridge", { bridge: dialog.bridge });
              return { phase: "started" };
            })}
        >
          ${dialog.busy ? "Connecting" : "Connect"}
        </button>
      </div>
    `;
  }

  _deviceCount({ name }) {
    return this._data.devices.filter((d) => d.bridge === name).length;
  }

  // The bridges that can get the devices of one that is gone
  _successors(bridge) {
    if (bridge.backup_state !== "on") return [];
    return this._data.bridges.filter(
      (b) => b.online && b.can_take_over && !this._deviceCount(b),
    );
  }

  _renderBridgeUpdate(bridge) {
    if (this._restartsWithUpdate(bridge)) {
      return html`<p class="hint" role="status">
        The bridge restarts with its new version. This takes about a minute.
      </p>`;
    }
    const update = bridge.online && this._bridgeUpdate(bridge);
    if (!update) return nothing;
    if (update.running) {
      return html`<p class="hint" role="status">Installing version ${update.latest}</p>
        <progress max="100" .value=${update.percent ?? 0} aria-label="Progress"></progress>`;
    }
    return html`<div class="offer">
      <p>
        <strong>Version ${update.latest} is available</strong>
        <span class="secondary">
          Your devices stay paired. They can't reach the bridge for about a minute.
        </span>
      </p>
      <button class="primary" @click=${() => this._installOnBridge(bridge)}>Install</button>
    </div>`;
  }

  // Only what needs attention. The key itself is in its settings
  _renderBackup(bridge, devices) {
    if (!bridge.online) return nothing;
    if (this._showsReturn(bridge)) return this._renderReturn(bridge);
    const { backup_state: state, backup_error: error } = bridge;
    if (state === "unreadable") {
      return this._renderOffer(
        "This bridge can't open the backup",
        "It found a backup of earlier devices, but that has another key. If you saved the key, enter it before you pair a device, and they all come back. Without it, pair them again.",
        html`<button @click=${() => this._openBackupKey("enter")}>Enter the key</button>`,
      );
    }
    // A new bridge gets the key and its devices in a moment
    if (!devices || this._now - Date.parse(bridge.since) < SHORT_BREAK_MS) return nothing;
    if (bridge.health.devices === 0 && ["none", "off"].includes(state)) {
      return this._renderOffer(
        `This bridge doesn't know your ${count(devices, "device")}`,
        "It is new and found no backup. Pair them again, and they keep their names and their history.",
        html`<button @click=${() => this._openPairing(bridge.name)}>Pair</button>`,
      );
    }
    if (!this._data.has_backup_key) return nothing;
    const guide = html`<a class="button" href="${DOCS}/backup#backup-of-the-bridge" target="_blank" rel="noreferrer"
      >Show how</a
    >`;
    if (state === "failed" || (error && state !== "on")) {
      return this._renderOffer(
        "The backup doesn't work",
        error ? `${error}.` : "If this bridge breaks, you have to pair its devices again.",
        guide,
      );
    }
    if (state !== "off") return nothing;
    return this._renderOffer(
      "This bridge has no backup",
      `If it breaks, you have to pair its ${count(devices, "device")} again.`,
      guide,
    );
  }
};
