// What a device and a bridge are called, and how they are doing.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import {
  LOW_BATTERY, RELAY_SIGNAL_SINCE, FIRST_RELAY_SINCE, DIRECT, FIRST_RELAY_SIGNAL_SINCE, icon, signal, duration, ago,
  isNewer, count, clock, STARTS, AGAIN, AGAIN_TIMES, AGAIN_WHILE, changes,
} from "./words.js";

export const Status = (Base) => class extends Base {
  _bridge(name) {
    return this._data.bridges.find((b) => b.name === name);
  }

  _name(device) {
    return this.hass.devices[device.device_id]?.name_by_user || device.name;
  }

  _bridgeOwnName(bridge) {
    return this.hass.devices[bridge.device_id]?.name_by_user || bridge.title;
  }

  // Every bridge has the same name until someone changes it, so then part of the address helps
  _bridgeName(bridge) {
    const name = this._bridgeOwnName(bridge);
    const same = this._data.bridges.filter((b) => this._bridgeOwnName(b) === name).length > 1;
    return same && bridge.mac ? `${name} ${bridge.mac.slice(-6).toUpperCase()}` : name;
  }

  _area(device) {
    return this.hass.areas[this.hass.devices[device.device_id]?.area_id]?.name;
  }

  _battery(device) {
    const entity = device.entities.find(
      (e) => e.device_class === "battery" && e.platform === "sensor" && e.entity_id,
    );
    const level = parseFloat(this.hass.states[entity?.entity_id]?.state);
    return Number.isFinite(level) ? Math.round(level) : null;
  }

  // A binary sensor only says if the battery is low
  _isBatteryLow(device) {
    const level = this._battery(device);
    if (level !== null) return level < LOW_BATTERY;
    return device.entities.some(
      (e) =>
        e.device_class === "battery" &&
        e.platform === "binary_sensor" &&
        this.hass.states[e.entity_id]?.state === "on",
    );
  }

  // Without its bridge, nobody can hear a device
  _isQuiet(device) {
    return device.quiet && Boolean(this._bridge(device.bridge)?.online);
  }

  // Then its relay is the likely cause
  _isBehindQuiet(device) {
    const relay = this._relay(device);
    if (!relay || relay.relay === device.mac) return false;
    return this._isQuiet(device) && this._isQuiet(relay);
  }

  _relay(device) {
    return device.relay && this._data.devices.find((d) => d.mac === device.relay);
  }

  // The name of the relay that a device uses, if it uses one
  _via(device) {
    const relay = this._relay(device);
    if (relay) return this._name(relay);
    return device.route && device.route !== "Bridge" ? device.route : undefined;
  }

  // The name of the relay before that one, if there are two and the last one said it
  _firstRelay(device) {
    const first =
      device.relays > 1 && this._data.devices.find((d) => d.mac === device.first_relay);
    return first ? this._name(first) : undefined;
  }

  // The whole way for people
  _viaText(device) {
    const via = this._via(device);
    if (!via || !(device.relays > 1)) return via;
    const first = this._firstRelay(device);
    return first ? `${first}, then ${via}` : `${via} (${device.relays} relays)`;
  }

  // The relay that hears the device itself: the only one, or the first one of two. If the last one
  // hasn't said which that is, there is no name.
  _nextRelay(device) {
    return device.relays > 1 ? this._firstRelay(device) : this._via(device);
  }

  // How well its next radio hears a device: the bridge, or the relay that it uses
  _rssi(device) {
    return this._via(device) ? (device.relay_rssi ?? null) : device.rssi;
  }

  // The same relay as in _nextRelay(), but not only its name
  _listener(device) {
    const mac = device.relays > 1 ? device.first_relay : device.relay;
    return this._data.devices.find((d) => d.mac === mac);
  }

  // In place of the signal, if there is none
  _noSignal(device) {
    if (!this._via(device)) return "Unknown";
    // It never says one, while the others only haven't yet
    return this._listener(device)?.model.includes("ESP8266") ? "Not available" : "Not measured";
  }

  // Why nobody knows how well a relay hears the devices behind it. what is one or all of them.
  _whyNoSignal(device, what) {
    const via = this._nextRelay(device);
    if (!via) {
      return `The bridge doesn't know yet which relay is before ${this._via(device)}. That can take a few reports, and ${this._via(device)} needs espnow2mqtt ${FIRST_RELAY_SINCE} or later.`;
    }
    const relay = this._listener(device);
    const bridge = this._bridge(device.bridge);
    if (relay?.model.includes("ESP8266")) {
      return `${via} is an ESP8266, which can't measure how well it hears ${what}.`;
    }
    const since = device.relays > 1 ? FIRST_RELAY_SIGNAL_SINCE : RELAY_SIGNAL_SINCE;
    const isOld = (version, first) => !version || isNewer(first, version);
    const old = [
      bridge && isOld(bridge.health.version, since) && this._bridgeName(bridge),
      relay && isOld(relay.library, RELAY_SIGNAL_SINCE) && via,
    ].filter(Boolean);
    return old.length
      ? `To see how well ${via} hears ${what}, update ${old.join(" and ")} to espnow2mqtt ${since} or later.`
      : `${via} hasn't said yet how well it hears ${what}. That can take a few reports.`;
  }

  // The relays that a device can use: those that pass something on, or could
  _relaysFor(device) {
    const { devices } = this._data;
    const used = new Set(devices.flatMap((d) => [d.relay, d.first_relay]));
    return this._byName(
      devices.filter(
        (d) =>
          d !== device &&
          d.bridge === device.bridge &&
          (d.is_relay || used.has(d.mac) || d.mac === device.connection),
      ),
    );
  }

  // The ways that a device can go, and how to say them
  _waysFor(device) {
    return [
      ["", "Automatic"],
      [DIRECT, "Straight to the bridge"],
      ...this._relaysFor(device).map((relay) => [relay.mac, `Through ${this._name(relay)}`]),
    ];
  }

  // What the user chose, or how it is without that
  _connectionText(device) {
    if (!device.connection) return "Automatic";
    if (device.connection === DIRECT) return "Straight to the bridge";
    return `Through ${this._name(this._data.devices.find((d) => d.mac === device.connection))}`;
  }

  _lossAdvice(device, via) {
    const rssi = this._rssi(device);
    const isGood = rssi !== null && signal(rssi).tone === "good";
    if (via) {
      const near = this._nextRelay(device) ?? via;
      const isRelayGood = device.rssi !== null && signal(device.rssi).tone === "good";
      if (rssi === null || isGood === isRelayGood) {
        return `Move it closer to ${near}, or ${via} closer to the bridge.`;
      }
      return isGood ? `Move ${via} closer to the bridge.` : `Move it closer to ${near}.`;
    }
    if (!isGood) return "Move it closer to the bridge, or put a relay in between.";
    const near = "Its signal is good, so the distance is not the cause.";
    // Only firmware that is newer than that says its version of espnow2mqtt
    return device.model.includes("ESP8266") && !device.library
      ? `${near} Firmware with espnow2mqtt before 0.6.0 loses about half of them on an ESP8266, so update it if yours is older.`
      : `${near} It can be other Wi-Fi traffic on the same channel. Try another channel ${
          this._bridge(device.bridge)?.can_set_channel ? "in the settings of the bridge" : "on the router"
        }.`;
  }

  // What is wrong with a device, each with an icon and what to do about it
  _problems(device) {
    const problems = [];
    const via = this._via(device);
    const isQuiet = this._isQuiet(device);
    if (isQuiet) {
      // Its entities can be unavailable, so the battery is also what the integration remembers
      const silence = duration((this._now - Date.parse(device.last_seen)) / 1000);
      const behind = this._data.devices.filter((d) => d.relay === device.mac).length;
      let advice = "Check its power or battery, and if it is still in range.";
      if (this._isBehindQuiet(device)) {
        advice = `It connects through ${via}, which is silent too, so check that one first.`;
      } else if (behind) {
        advice = `${count(behind, "device")} connected through it. Check its power.`;
      } else if (this._isBatteryLow(device) || device.low_battery) {
        advice = "Its battery was low, so it is probably empty. Replace or charge it.";
      }
      const texts = [
        `No report for ${silence}.`,
        device.expire_after
          ? device.expire_after < 60
            ? "It should report more than once a minute."
            : `It should report at least every ${duration(device.expire_after)}.`
          : device.interval && !device.awake && `Before that, it reported every ${duration(device.interval)}.`,
        advice,
      ];
      problems.push({ symbol: "clock-alert-outline", tone: "warn", text: texts.filter(Boolean).join(" ") });
    }
    if (!isQuiet && device.problem) {
      problems.push({
        symbol: "shape-outline",
        tone: "bad",
        text: `The bridge can't use what this device sends, because ${device.problem}.`,
      });
    }
    if (!isQuiet && device.connection && device.choice_failed) {
      const isDirect = device.connection === DIRECT;
      const way = isDirect ? "without a relay" : this._connectionText(device).replace("Through", "through");
      problems.push({
        symbol: "transit-connection-variant",
        tone: "warn",
        text: `It doesn't reach the bridge ${way}, so it uses another way for now. The bridge tries again by itself.`,
      });
    }
    if (!isQuiet && this._isBatteryLow(device)) {
      const battery = this._battery(device);
      problems.push({
        symbol: "battery-alert-variant-outline",
        tone: "bad",
        text: `${battery === null ? "The battery is low." : `The battery is at ${battery}%.`} Replace or charge it soon.`,
      });
    }
    if (device.lossy && !isQuiet) {
      const rssi = this._rssi(device);
      const isWeak = rssi !== null && signal(rssi).word === "Weak";
      problems.push({
        symbol: "signal-off",
        tone: "warn",
        text: `${isWeak ? "Its signal is weak, and " : ""}${device.loss}% of its packets get lost. ${this._lossAdvice(device, via)}`,
      });
    }
    const starts = this._startsAgain(device);
    if (starts) {
      problems.push({
        symbol: "restart-alert",
        tone: "bad",
        text: `${AGAIN[starts.message]} ${starts.times} times since ${this._when(starts.since)}. ${STARTS[starts.message][1]}`,
      });
    }
    if (device.update?.problem && this._waitsForInstall(device)) {
      problems.push({
        symbol: "package-variant-remove",
        tone: "warn",
        text: `The update to ${this._version(device.update.latest)} failed. ${device.update.problem}.`,
        update: true,
      });
    }
    return problems;
  }

  // The line of the activity for a device that crashed again and again, and not long ago
  _startsAgain(device) {
    const last = this._data.activity.findLast((a) => a.mac === device.mac && a.type === "started");
    const isLoop = last && last.message in AGAIN && last.times >= AGAIN_TIMES;
    return isLoop && this._now - Date.parse(last.time) < AGAIN_WHILE ? last : null;
  }
};
