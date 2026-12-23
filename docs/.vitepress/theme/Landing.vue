<script setup lang="ts">
import { withBase } from 'vitepress'
import PacketPath from './PacketPath.vue'

const REPO = 'https://github.com/shakogegia/espnow2mqtt'

const facts = [
  ['Add devices without reflashing the bridge', 'A device describes its own sensors and controls when it pairs. The bridge turns that into Home Assistant entities.'],
  ['Commands wait for sleeping devices', 'Turn a switch in Home Assistant and the bridge holds the command until the device next wakes.'],
  ['Devices can read Home Assistant', 'The bridge caches the entity states that devices ask for, so one that wakes up gets its answer from the bridge.'],
  ['Devices can run actions', 'A button can call light.toggle. Home Assistant runs only the actions and entities you list for that device.'],
  ['Packets are encrypted', 'Each device gets its own key when it pairs. Changed and replayed packets are refused.'],
]

const pages = [
  ['hardware-test', 'Flash the bridge and pair', 'From two empty boards to a working device'],
  ['home-assistant', 'Home Assistant setup', 'Let devices run actions and read states'],
  ['devices', 'Make a device', 'In ESPHome YAML, Arduino or ESP-IDF'],
  ['boards', 'Boards', 'What the bridge and devices need'],
  ['troubleshooting', 'Troubleshooting', 'What the messages mean and what to try'],
  ['design', 'Design', 'Delivery, security and their limits'],
]
</script>

<template>
  <div class="landing">
    <section class="hero band">
      <div class="top">
        <h1>Battery-powered ESP32 devices in Home&nbsp;Assistant</h1>
        <div>
          <p>
            A device wakes, sends one short ESP-NOW packet and goes back to sleep. It never joins
            your Wi-Fi. A small bridge passes the packet on over MQTT, and the device shows up in
            Home Assistant by itself.
          </p>
          <p class="actions">
            <a class="main" :href="withBase('/hardware-test')">Flash the bridge</a>
            <a :href="REPO">View on GitHub</a>
          </p>
        </div>
      </div>
      <PacketPath />
    </section>

    <section class="status band">
      <h2>Not tested on real boards yet</h2>
      <p>
        The bridge, pairing and the device library are written, and they pass their tests and a
        simulated radio that loses, doubles and replays packets. Nothing has run on real hardware so
        far, and nobody else has reviewed the security design. Don't rely on it for anything
        important.
      </p>
    </section>

    <section class="code band">
      <div>
        <h2>A whole device fits on one screen</h2>
        <p>
          Name what the device measures, and the library handles pairing, encryption, resending and
          sleep. Use Arduino or ESP-IDF for the best battery life, or ESPHome for anything it
          already has a component for.
        </p>
        <p><a :href="withBase('/devices')">Make a device</a></p>
      </div>
      <Content class="vp-doc sample" />
    </section>

    <section class="facts band">
      <h2>What the bridge does for you</h2>
      <dl>
        <div v-for="[title, text] in facts" :key="title">
          <dt>{{ title }}</dt>
          <dd>{{ text }}</dd>
        </div>
      </dl>
    </section>

    <section class="pages band">
      <h2>Read the docs</h2>
      <ul>
        <li v-for="[path, title, text] in pages" :key="path">
          <a :href="withBase(`/${path}`)"><b>{{ title }}</b><span>{{ text }}</span></a>
        </li>
      </ul>
    </section>

    <footer class="band">
      <p>
        Open source under the <a :href="`${REPO}/blob/main/LICENSE`">Apache License 2.0</a>.
        Firmware built with ESPHome falls under the GPL-3.0 as a whole.
      </p>
      <p>Not affiliated with Home Assistant, ESPHome or Espressif.</p>
    </footer>
  </div>
</template>

<style scoped>
.landing {
  --field: #cb2f18;
  --deep: #8f1d0d;
  font-size: 17px;
  line-height: 1.55;
  overflow-x: clip;
}
.band {
  padding: clamp(40px, 6vw, 80px) max(24px, calc((100vw - 1200px) / 2));
}
h1,
h2 {
  font-stretch: 116%;
  font-weight: 720;
  line-height: 1.08;
  letter-spacing: -0.015em;
  text-wrap: balance;
}
h2 {
  font-size: clamp(27px, 3.2vw, 38px);
}
.hero {
  background: var(--field);
  color: #fff;
  padding-block: clamp(36px, 5vw, 64px) clamp(28px, 3vw, 44px);
}
.top {
  display: grid;
  gap: 24px clamp(32px, 6vw, 88px);
  align-items: end;
}
h1 {
  font-size: clamp(34px, 4.6vw, 56px);
}
.actions {
  display: flex;
  flex-wrap: wrap;
  gap: 12px;
  margin-top: 22px;
}
.actions a {
  padding: 11px 20px;
  border: 2px solid #fff;
  border-radius: 6px;
  font-weight: 650;
}
.actions .main {
  background: #fff;
  color: var(--deep);
}
.landing a:focus-visible {
  outline: 3px solid currentColor;
  outline-offset: 3px;
}
.status {
  background: #1d1310;
  color: #f6ebe7;
}
.status,
.code {
  display: grid;
  gap: 20px clamp(32px, 6vw, 88px);
}
.code {
  align-items: center;
}
.code p {
  margin-top: 16px;
  max-width: 62ch;
}
.code > *,
.sample {
  min-width: 0;
}
.code a,
footer a {
  color: var(--vp-c-brand-1);
  font-weight: 600;
  text-decoration: underline;
  text-underline-offset: 3px;
}
.facts {
  background: var(--vp-c-bg-alt);
}
.facts dl {
  margin-top: 32px;
}
.facts dl div {
  display: grid;
  gap: 4px clamp(32px, 6vw, 88px);
  padding: 18px 0;
  border-top: 1px solid var(--vp-c-divider);
}
.facts dd {
  margin: 0;
}
.facts dt {
  font-weight: 680;
  font-size: 19px;
}
.pages ul {
  display: grid;
  gap: 0 48px;
  margin-top: 28px;
}
.pages a {
  display: block;
  padding: 16px 0;
  border-top: 1px solid var(--vp-c-divider);
}
.pages b {
  display: block;
  color: var(--vp-c-brand-1);
  font-weight: 680;
}
.pages a:hover b {
  text-decoration: underline;
  text-underline-offset: 3px;
}
.pages span,
footer {
  color: var(--vp-c-text-2);
}
.landing footer {
  padding-block: 28px;
  border-top: 1px solid var(--vp-c-divider);
  font-size: 15px;
}
@media (min-width: 860px) {
  .top {
    grid-template-columns: 1.15fr 1fr;
  }
  .status,
  .code,
  .facts dl div {
    grid-template-columns: 1fr 1.4fr;
  }
}
@media (min-width: 640px) {
  .pages ul {
    grid-template-columns: 1fr 1fr;
  }
}
</style>
