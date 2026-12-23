<script setup lang="ts">
// Shows how a packet travels between a device and Home Assistant.
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'

interface Step {
  link: 0 | 1 | 2 // device-bridge, bridge-broker, broker-Home Assistant
  back?: boolean // towards the device
  packet: string
  text: string
  awake?: boolean
  held?: boolean // the bridge holds a command
  shown?: string // what Home Assistant shows, if it changed
}

const stories: { name: string; before: string; steps: Step[] }[] = [
  {
    name: 'A sensor reports',
    before: '21.9 °C',
    steps: [
      { link: 0, packet: '22.4 °C', text: 'The device wakes and sends its reading, encrypted.', awake: true },
      { link: 0, back: true, packet: 'got it', text: 'The bridge checks the packet and answers. The device goes back to sleep.', awake: true },
      { link: 1, packet: '22.4 °C', text: 'The bridge publishes the value over MQTT.' },
      { link: 2, packet: '22.4 °C', text: 'Home Assistant shows the new value.', shown: '22.4 °C' },
    ],
  },
  {
    name: 'You flip a switch',
    before: 'Pump off',
    steps: [
      { link: 2, back: true, packet: 'turn on', text: 'You turn on the pump in Home Assistant.' },
      { link: 1, back: true, packet: 'turn on', text: 'The device is asleep, so the bridge holds the command.', held: true },
      { link: 0, packet: 'hello', text: 'The device wakes and asks for news.', awake: true, held: true },
      { link: 0, back: true, packet: 'turn on', text: 'The bridge hands over the command, and the device turns on the pump.', awake: true },
      { link: 0, packet: 'on', text: 'The device reports its new state, which reaches Home Assistant.', awake: true, shown: 'Pump on' },
    ],
  },
  {
    name: 'A button runs an action',
    before: 'Light off',
    steps: [
      { link: 0, packet: 'toggle', text: 'You press the button. The device wakes and asks for light.toggle.', awake: true },
      { link: 1, packet: 'toggle', text: 'The bridge publishes the request over MQTT.' },
      { link: 2, packet: 'toggle', text: 'Home Assistant checks that this device may do that, then toggles the light.', shown: 'Light on' },
    ],
  },
]

const story = ref(0)
const at = ref(0)
const playing = ref(false)
let timer: ReturnType<typeof setInterval> | undefined

const steps = computed(() => stories[story.value].steps)
const step = computed(() => steps.value[at.value])
const shown = computed(() => step.value.shown ?? stories[story.value].before)

function play(on: boolean) {
  clearInterval(timer)
  playing.value = on
  if (on) timer = setInterval(() => (at.value = (at.value + 1) % steps.value.length), 3000)
}
function choose(index: number) {
  story.value = index
  at.value = 0
  if (playing.value) play(true)
}
function show(index: number) {
  at.value = index
  play(false)
}

onMounted(() => play(!matchMedia('(prefers-reduced-motion: reduce)').matches))
onBeforeUnmount(() => clearInterval(timer))
</script>

<template>
  <div class="path">
    <div class="controls">
      <button
        v-for="(s, i) in stories"
        :key="s.name"
        type="button"
        :aria-pressed="i === story"
        @click="choose(i)"
      >
        {{ s.name }}
      </button>
      <button type="button" class="play" @click="play(!playing)">{{ playing ? 'Pause' : 'Play' }}</button>
    </div>

    <div class="row" aria-hidden="true">
      <div class="node">
        <svg viewBox="0 0 160 120" :class="{ dim: !step.awake }">
          <path class="shade" d="M20 104h128v8H20z" />
          <rect x="14" y="66" width="132" height="38" rx="6" fill="#f3e6e1" />
          <rect x="14" y="88" width="132" height="16" rx="6" fill="#dcc4bc" />
          <rect x="14" y="66" width="30" height="38" rx="6" fill="#1d1310" />
          <rect x="146" y="78" width="6" height="14" rx="2" fill="#dcc4bc" />
          <path d="M64 85h14M118 85h14m-7-7v14" stroke="#1d1310" stroke-width="3" />
          <rect x="34" y="18" width="92" height="46" rx="4" fill="#2b1b17" />
          <path d="M42 26v14h6V26h6v14h6V26h6v14" fill="none" stroke="#e9b79f" stroke-width="2.5" />
          <rect x="76" y="27" width="26" height="26" rx="2" fill="#6b5b56" />
          <rect x="76" y="27" width="26" height="8" rx="2" fill="#85736d" />
          <circle class="glow" cx="114" cy="32" r="11" />
          <circle class="led" cx="114" cy="32" r="4.5" />
          <path d="M40 58h80" stroke="#e9b79f" stroke-width="4" stroke-dasharray="4 5" />
        </svg>
        <b>Your device</b>
        <span>{{ step.awake ? 'Awake' : 'Asleep' }}</span>
      </div>

      <div class="link">
        <small>ESP-NOW</small>
        <i v-if="step.link === 0" :key="`${story}-${at}`" :class="{ back: step.back }">{{ step.packet }}</i>
      </div>

      <div class="node">
        <svg viewBox="0 0 160 120">
          <path class="shade" d="M34 104h100v8H34z" />
          <path d="M80 98v16" stroke="#1d1310" stroke-width="9" />
          <rect x="70" y="86" width="20" height="18" rx="2" fill="#dcc4bc" />
          <rect x="46" y="12" width="68" height="80" rx="6" fill="#2b1b17" />
          <path d="M54 20v12h7V20h7v12h7V20h7v12h7V20h7v12h7V20" fill="none" stroke="#e9b79f" stroke-width="2.5" />
          <rect x="60" y="42" width="40" height="32" rx="3" fill="#f3e6e1" />
          <rect x="60" y="62" width="40" height="12" rx="3" fill="#dcc4bc" />
          <path d="M51 40v44M109 40v44" stroke="#e9b79f" stroke-width="4" stroke-dasharray="4 5" />
          <circle cx="102" cy="83" r="3.5" fill="#ffe08a" />
        </svg>
        <b>Bridge</b>
        <span>{{ step.held ? 'Holds 1 command' : 'ESP32-C3, always on' }}</span>
      </div>

      <div class="link">
        <small>MQTT</small>
        <i v-if="step.link === 1" :key="`${story}-${at}`" :class="{ back: step.back }">{{ step.packet }}</i>
      </div>

      <div class="node">
        <svg viewBox="0 0 160 120">
          <path class="shade" d="M30 104h108v8H30z" />
          <rect x="24" y="22" width="112" height="82" rx="6" fill="#f3e6e1" />
          <path d="M24 78h112v20a6 6 0 0 1-6 6H30a6 6 0 0 1-6-6z" fill="#dcc4bc" />
          <rect x="34" y="34" width="92" height="16" rx="3" fill="#2b1b17" />
          <rect x="34" y="56" width="92" height="16" rx="3" fill="#2b1b17" />
          <circle cx="116" cy="42" r="3" fill="#ffe08a" />
          <circle cx="116" cy="64" r="3" fill="#ffe08a" />
          <path d="M42 42h40M42 64h40" stroke="#6b5b56" stroke-width="3" />
        </svg>
        <b>Mosquitto</b>
        <span>Your MQTT broker</span>
      </div>

      <div class="link">
        <small>MQTT</small>
        <i v-if="step.link === 2" :key="`${story}-${at}`" :class="{ back: step.back }">{{ step.packet }}</i>
      </div>

      <div class="node">
        <svg viewBox="0 0 160 120">
          <path class="shade" d="M20 104h128v8H20z" />
          <rect x="10" y="14" width="140" height="90" rx="9" fill="#1d1310" />
          <rect x="18" y="22" width="124" height="74" rx="3" fill="#fff" />
          <rect x="18" y="22" width="124" height="15" rx="3" fill="#f3e6e1" />
          <text x="80" y="74" text-anchor="middle">{{ shown }}</text>
        </svg>
        <b>Home Assistant</b>
        <span>{{ step.shown ? 'Updated' : 'Dashboard' }}</span>
      </div>
    </div>

    <ol>
      <li v-for="(s, i) in steps" :key="`${story}-${i}`" :aria-current="i === at ? 'step' : undefined">
        <button type="button" @click="show(i)">{{ s.text }}</button>
      </li>
    </ol>
  </div>
</template>

<style scoped>
.path {
  margin-top: clamp(28px, 4vw, 52px);
}
.controls {
  display: flex;
  flex-wrap: wrap;
  gap: 8px;
}
.controls button {
  min-height: 44px;
  padding: 0 16px;
  border-radius: 6px;
  background: #a92411;
  color: #fff;
  font-weight: 600;
  font-size: 16px;
}
.controls button[aria-pressed='true'] {
  background: #fff;
  color: #8f1d0d;
}
.controls .play {
  background: none;
  text-decoration: underline;
  text-underline-offset: 3px;
}
button:focus-visible {
  outline: 3px solid #fff;
  outline-offset: 2px;
}
.row {
  display: flex;
  align-items: flex-start;
  margin-top: 28px;
}
.node {
  flex: 0 0 clamp(110px, 15vw, 190px);
  text-align: center;
  line-height: 1.35;
}
.node svg {
  display: block;
  width: 100%;
  margin-bottom: 8px;
}
.node b,
.node span {
  display: block;
}
.node span {
  font-size: 15px;
}
.shade {
  fill: #9c200f;
}
.led {
  fill: #ffe08a;
}
.glow {
  fill: #ffe08a;
  opacity: 0.35;
}
.dim .led {
  fill: #6b5b56;
}
.dim .glow {
  opacity: 0;
}
text {
  font: 700 23px 'Archivo Variable', sans-serif;
  fill: #1d1310;
}
.link {
  position: relative;
  flex: 1;
  height: 0;
  margin-top: clamp(41px, 5.6vw, 71px);
  border-top: 3px dotted #ffb8a6;
}
.link small {
  position: absolute;
  inset: 10px 0 auto;
  text-align: center;
  white-space: nowrap;
  font-size: 14px;
}
.link i {
  position: absolute;
  top: -1.5px;
  left: 50%;
  translate: -50% -50%;
  padding: 3px 10px;
  border-radius: 5px;
  background: #fff;
  color: #1d1310;
  font-style: normal;
  font-weight: 700;
  font-size: 15px;
  white-space: nowrap;
  animation: go 1.4s ease-in-out;
}
.link i.back {
  animation-name: back;
}
@keyframes go {
  from { left: 0; }
}
@keyframes back {
  from { left: 100%; }
}
ol {
  display: grid;
  grid-auto-flow: column;
  grid-auto-columns: minmax(0, 1fr);
  gap: 20px;
  margin-top: 28px;
}
li button {
  width: 100%;
  height: 100%;
  padding-top: 12px;
  border-top: 3px solid #e8806c;
  text-align: left;
  font-size: 16px;
  line-height: 1.4;
  display: flex;
}
li[aria-current] button {
  border-color: #fff;
  font-weight: 650;
}
@media (max-width: 760px) {
  .row {
    display: grid;
    gap: 0;
  }
  .node {
    display: grid;
    grid-template-columns: 96px 1fr;
    column-gap: 18px;
    text-align: left;
  }
  .node svg {
    grid-row: 1 / 3;
    margin: 0;
  }
  .node b {
    align-self: end;
  }
  .link {
    height: 46px;
    width: 0;
    margin: 4px 0 4px 46px;
    border-top: 0;
    border-left: 3px dotted #ffb8a6;
  }
  .link small {
    inset: 11px auto auto 90px;
  }
  .link i {
    top: 50%;
    left: -1.5px;
    animation-name: down;
  }
  .link i.back {
    animation-name: up;
  }
  ol {
    grid-auto-flow: row;
    gap: 0;
  }
  li button {
    padding: 12px 0;
    border-top-width: 2px;
  }
}
@keyframes down {
  from { top: 0; }
}
@keyframes up {
  from { top: 100%; }
}
@media (prefers-reduced-motion: reduce) {
  .link i {
    animation: none;
  }
}
</style>
