<script setup lang="ts">
import { withBase } from 'vitepress'
import NightHouse from './NightHouse.vue'

const REPO = 'https://github.com/shakogegia/espnow2mqtt'

const start = [
  ['Flash the bridge', 'Paste one config into ESPHome in Home Assistant, set your chip, and install it over USB.', 'install', 'Install'],
  ['Flash a device', 'Use the short example config, or write your own in ESPHome or Arduino.', 'devices', 'Make a device'],
  ['Pair it', 'Turn on Pair new devices in Home Assistant and hold the device within a meter of the bridge.', 'troubleshooting', 'If it does not appear'],
]

const reference = [
  ['boards', 'Boards', 'What the bridge and devices need'],
  ['home-assistant', 'Actions and states', 'What devices can do in Home Assistant'],
  ['design', 'Design', 'Delivery, security, limits'],
  ['protocol', 'Protocol reference', 'Packet layout and MQTT topics'],
]
</script>

<template>
  <div class="landing">
    <section class="hero">
      <div class="inner">
        <div class="words">
          <h1>espnow2mqtt</h1>
          <p>
            An ESP32 bridge between ESP-NOW devices and Home Assistant. Devices send short
            encrypted packets without joining Wi-Fi, so they can run on a battery and sleep between
            reports. The bridge forwards them over MQTT.
          </p>
          <p class="actions">
            <a class="main" :href="withBase('/install')">Install</a>
            <a :href="REPO">View on GitHub</a>
          </p>
        </div>
        <div class="scene"><NightHouse /></div>
      </div>
    </section>

    <section class="status">
      <p>
        <b>Status: in development.</b> The code passes its tests and simulations. It has not run on
        real boards yet, and nobody else has reviewed the security design.
      </p>
    </section>

    <section class="band code">
      <h2>Example device</h2>
      <div class="pair">
        <Content class="vp-doc sample" />
        <div class="card" role="img" aria-label="Example of the device in Home Assistant">
          <b>Sensor</b>
          <dl>
            <div class="big"><dt>Temperature</dt><dd>22.4 °C</dd></div>
            <div><dt>Signal strength</dt><dd>−58 dBm</dd></div>
            <div><dt>Packet loss</dt><dd>0 %</dd></div>
            <div><dt>Last seen</dt><dd>2 minutes ago</dd></div>
          </dl>
          <small>Example values</small>
        </div>
      </div>
      <p class="note">
        A temperature sensor that reports and sleeps, and the entities it gets in Home Assistant.
        The bridge adds signal strength, packet loss and last seen to every device.
      </p>
    </section>

    <section class="band features">
      <h2>Features</h2>
      <div class="tiles">
        <article class="dark-tile">
          <svg viewBox="0 0 220 90" aria-hidden="true">
            <path d="M10 74h200" stroke="#3a5b65" stroke-width="4" stroke-linecap="round" />
            <rect x="14" y="34" width="52" height="30" rx="8" fill="#ffcdb8" />
            <rect x="74" y="34" width="52" height="30" rx="8" fill="#ff9a78" />
            <rect x="134" y="34" width="52" height="30" rx="8" fill="#e8603c" />
            <path d="m30 49 7 7 13-14M90 49l7 7 13-14M150 49l7 7 13-14" fill="none" stroke="#12282f" stroke-width="4" stroke-linecap="round" stroke-linejoin="round" />
          </svg>
          <h3>Command queue</h3>
          <p>The bridge holds commands from Home Assistant until the device next wakes.</p>
        </article>
        <article class="coral-tile">
          <svg viewBox="0 0 220 90" aria-hidden="true">
            <rect x="12" y="20" width="40" height="54" rx="7" fill="#12282f" />
            <path d="M20 28v8h7v-8h7v8h7v-8" fill="none" stroke="#ffcdb8" stroke-width="3" />
            <path d="M62 47h34" stroke="#12282f" stroke-width="5" stroke-linecap="round" stroke-dasharray="1 11" />
            <rect x="106" y="14" width="46" height="28" rx="8" fill="#fff" />
            <rect x="160" y="14" width="46" height="28" rx="8" fill="#fff" />
            <rect x="106" y="50" width="46" height="28" rx="8" fill="#fff" />
            <rect x="160" y="50" width="46" height="28" rx="8" fill="none" stroke="#12282f" stroke-width="3" stroke-dasharray="6 6" />
            <path d="M183 57v14M176 64h14" stroke="#12282f" stroke-width="4" stroke-linecap="round" />
          </svg>
          <h3>MQTT discovery</h3>
          <p>A device sends a list of its entities when it pairs, and the bridge publishes them to Home Assistant. Adding a device doesn't change the bridge's firmware.</p>
        </article>
        <article>
          <h3>State cache</h3>
          <p>The bridge caches Home Assistant states that devices ask for, up to 64.</p>
        </article>
        <article>
          <h3>Actions</h3>
          <p>A device can call an action such as <code>light.toggle</code>. A blueprint runs it if you allowed it for that device.</p>
        </article>
        <article>
          <h3>Encryption</h3>
          <p>AES-128-CCM with one key per device, created when it pairs. Replayed packets are refused.</p>
        </article>
      </div>
    </section>

    <section class="band start">
      <h2>Setup</h2>
      <ol>
        <li v-for="[title, text, path, link] in start" :key="path">
          <h3>{{ title }}</h3>
          <p>{{ text }}</p>
          <a :href="withBase(`/${path}`)">{{ link }}</a>
        </li>
      </ol>
    </section>

    <footer>
      <div class="inner">
        <ul>
          <li v-for="[path, title, text] in reference" :key="path">
            <a :href="withBase(`/${path}`)">{{ title }}</a><span>{{ text }}</span>
          </li>
        </ul>
        <p>
          Open source under the <a :href="`${REPO}/blob/main/LICENSE`">Apache License 2.0</a>.
          Firmware built with ESPHome falls under the GPL-3.0 as a whole. Not affiliated with Home
          Assistant, ESPHome or Espressif.
        </p>
      </div>
    </footer>
  </div>
</template>

<style scoped>
.landing {
  --side: max(20px, calc((100% - 1200px) / 2));
  font-size: 17px;
  line-height: 1.6;
  overflow-x: clip;
}
h1,
h2,
h3,
.card b {
  line-height: 1.12;
  text-wrap: balance;
}
h1,
h2 {
  font-weight: 700;
  letter-spacing: -0.015em;
}
h2 {
  font-size: clamp(25px, 2.6vw, 32px);
}
h3 {
  font-size: 19px;
  font-weight: 650;
}
a:focus-visible {
  outline: 3px solid currentColor;
  outline-offset: 3px;
}

.hero {
  color: #fff;
  background: linear-gradient(#0f2830, #1d4d58);
}
.inner {
  padding-inline: var(--side);
}
.hero .inner {
  position: relative;
  display: grid;
}
.words {
  padding-top: clamp(36px, 6vw, 84px);
}
h1 {
  font-size: clamp(36px, 4.4vw, 54px);
  line-height: 1.03;
}
.words p {
  margin-top: 20px;
  max-width: 33em;
  color: #d3e3e5;
  font-size: 18px;
}
.words .actions {
  display: flex;
  flex-wrap: wrap;
  gap: 12px;
  margin-top: 26px;
}
.actions a {
  padding: 11px 24px;
  border-radius: 26px;
  border: 2px solid #6f949d;
  color: #fff;
  font-weight: 650;
}
.actions .main {
  background: #ff7d53;
  border-color: #ff7d53;
  color: #12282f;
}
.scene {
  display: contents;
}

.status {
  padding: 20px var(--side);
  background: #ffd9a3;
  color: #2b1c10;
}
.status p {
  max-width: 62em;
}

.band {
  padding: clamp(52px, 7vw, 96px) var(--side);
}
.pair {
  display: grid;
  gap: 24px;
  margin-top: 32px;
}
.pair > * {
  min-width: 0;
}
.sample :deep(.vp-code-group) {
  margin: 0;
}
.card {
  padding: 26px;
  border-radius: 20px;
  background: #17404a;
  color: #fff;
  align-self: center;
}
.card b {
  font-size: 24px;
}
.card dl div {
  display: flex;
  justify-content: space-between;
  gap: 16px;
  padding: 12px 0;
  border-top: 1px solid #35606a;
}
.card dl .big {
  display: block;
  border: 0;
  padding-bottom: 20px;
}
.card dd {
  margin: 0;
  font-weight: 600;
}
.card .big dd {
  font-size: 50px;
  line-height: 1.05;
}
.card dt,
.card small {
  color: #b5cdd1;
}
.card small {
  font-size: 14px;
}
.note {
  margin-top: 24px;
  max-width: 44em;
  color: var(--vp-c-text-2);
}

.features {
  background: var(--vp-c-bg-alt);
}
.tiles {
  display: grid;
  gap: 16px;
  margin-top: 32px;
}
article {
  padding: 26px;
  border-radius: 20px;
  background: var(--vp-c-bg);
}
article svg {
  height: 96px;
  margin-bottom: 20px;
}
article p {
  margin-top: 8px;
  color: var(--vp-c-text-2);
}
article code {
  font-size: 0.9em;
  font-family: var(--vp-font-family-mono);
  color: var(--vp-c-brand-1);
}
.dark-tile {
  background: #17404a;
  color: #fff;
}
.dark-tile p {
  color: #d3e3e5;
}
.coral-tile {
  background: #ffb093;
  color: #12282f;
}
.coral-tile p {
  color: #3a2a24;
}

.start ol {
  display: grid;
  gap: 32px 40px;
  margin-top: 36px;
  counter-reset: step;
}
.start li {
  counter-increment: step;
}
.start li::before {
  content: counter(step);
  display: grid;
  place-items: center;
  width: 44px;
  height: 44px;
  margin-bottom: 14px;
  border-radius: 50%;
  background: #ff7d53;
  color: #12282f;
  font-weight: 650;
}
.start p {
  margin: 8px 0 10px;
  color: var(--vp-c-text-2);
}
.start a {
  color: var(--vp-c-brand-1);
  font-weight: 600;
  text-decoration: underline;
  text-underline-offset: 3px;
}

footer {
  padding-block: 48px;
  background: #0b1b21;
  color: #a9c0c5;
  font-size: 16px;
}
footer ul {
  display: grid;
  gap: 20px 32px;
  margin-bottom: 40px;
}
footer li a {
  display: block;
  color: #fff;
  font-weight: 600;
}
footer a {
  text-decoration: underline;
  text-underline-offset: 3px;
}

@media (min-width: 860px) {
  .hero .inner {
    grid-template-columns: minmax(0, 0.82fr) minmax(0, 1fr);
    column-gap: 40px;
    align-items: end;
  }
  .words {
    align-self: center;
    padding-block: 56px;
  }
  .scene :deep(.house) {
    margin-top: 40px;
  }
  .pair {
    grid-template-columns: 1.35fr 1fr;
    gap: 40px;
  }
  .tiles {
    grid-template-columns: repeat(6, 1fr);
  }
  article {
    grid-column: span 2;
  }
  .dark-tile,
  .coral-tile {
    grid-column: span 3;
    padding: 34px;
  }
  .start ol {
    grid-template-columns: repeat(3, 1fr);
  }
  footer ul {
    grid-template-columns: repeat(4, 1fr);
  }
}
@media (max-width: 859px) {
  .scene :deep(.house) {
    width: calc(100% + 40px);
    margin: 12px -20px 0;
  }
}
</style>
