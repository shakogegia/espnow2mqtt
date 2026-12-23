<script setup lang="ts">
// A house at night. Three devices in it show how packets reach Home Assistant.
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'

type Point = [number, number]
type Curve = [Point, Point, Point] // start, control point, end

interface Step {
  over: 'air' | 'mqtt' // device-bridge or bridge-Home Assistant
  back?: boolean // towards the device
  packet: string
  text: string
  awake?: boolean
  held?: boolean // the bridge holds a command
  after?: boolean // Home Assistant shows the new state
}

const BRIDGE: Point = [462, 206]
const MQTT: Curve = [[462, 238], [506, 268], [452, 304]]

const stories: { name: string; air: Curve; before: string; after: string; steps: Step[] }[] = [
  {
    name: 'Report',
    air: [[74, 352], [190, 60], BRIDGE],
    before: '21.9 °C',
    after: '22.4 °C',
    steps: [
      { over: 'air', packet: '22.4 °C', text: 'The garden sensor wakes and sends its reading.', awake: true },
      { over: 'air', back: true, packet: 'got it', text: 'The bridge answers, and the sensor goes back to sleep.', awake: true },
      { over: 'mqtt', packet: '22.4 °C', text: 'The bridge publishes the value over MQTT, and Home Assistant shows it.', after: true },
    ],
  },
  {
    name: 'Command',
    air: [[606, 352], [628, 170], BRIDGE],
    before: 'Pump off',
    after: 'Pump on',
    steps: [
      { over: 'mqtt', back: true, packet: 'turn on', text: 'You turn on the pump. It is asleep, so the bridge holds the command.', held: true },
      { over: 'air', packet: 'hello', text: 'The pump wakes and asks for news.', awake: true, held: true },
      { over: 'air', back: true, packet: 'turn on', text: 'The bridge sends the command, and the pump starts.', awake: true },
      { over: 'air', packet: 'on', text: 'The pump reports its new state, which reaches Home Assistant.', awake: true, after: true },
    ],
  },
  {
    name: 'Action',
    air: [[262, 246], [350, 130], BRIDGE],
    before: 'Light off',
    after: 'Light on',
    steps: [
      { over: 'air', packet: 'toggle', text: 'You press the button by the bed. It wakes and asks for light.toggle.', awake: true },
      { over: 'mqtt', packet: 'toggle', text: 'Home Assistant checks that this button may do that, then turns on the light.', after: true },
    ],
  },
]

const story = ref(0)
const at = ref(0)
const travelled = ref(0.5) // 0 to 1, how far the packet is
const playing = ref(false)
let still = true
let timer: ReturnType<typeof setTimeout> | undefined
let frame = 0

const now = computed(() => stories[story.value])
const step = computed(() => now.value.steps[at.value])
const awake = (device: number) => story.value === device && !!step.value.awake
const updated = computed(() => !!step.value.after && travelled.value > 0.95)
const lamp = computed(() => story.value === 2 && updated.value)
const water = computed(() => story.value === 1 && (at.value === 3 || (at.value === 2 && travelled.value > 0.95)))

const path = ([a, b, c]: Curve) => `M${a} Q${b} ${c}`
const curve = computed(() => (step.value.over === 'air' ? now.value.air : MQTT))
const packet = computed(() => {
  const [a, b, c] = curve.value
  const t = step.value.back ? 1 - travelled.value : travelled.value
  return [0, 1].map((i) => (1 - t) ** 2 * a[i] + 2 * (1 - t) * t * b[i] + t ** 2 * c[i])
})

function send() {
  cancelAnimationFrame(frame)
  clearTimeout(timer)
  if (still) {
    // No motion: show the packet on its way, and the result at once.
    travelled.value = step.value.after ? 1 : 0.5
    return
  }
  const start = performance.now()
  const move = (time: number) => {
    const t = Math.min(1, Math.max(0, (time - start) / 1300))
    travelled.value = t * t * (3 - 2 * t)
    if (t < 1) frame = requestAnimationFrame(move)
  }
  travelled.value = 0
  frame = requestAnimationFrame(move)
  if (playing.value) timer = setTimeout(next, 3600)
}
function next() {
  at.value++
  if (at.value === now.value.steps.length) {
    at.value = 0
    story.value = (story.value + 1) % stories.length
  }
  send()
}
function show(newStory: number, newStep: number, play = false) {
  story.value = newStory
  at.value = newStep
  playing.value = play
  send()
}
function toggle() {
  playing.value = !playing.value
  if (playing.value) next()
  else clearTimeout(timer)
}

onMounted(() => {
  still = matchMedia('(prefers-reduced-motion: reduce)').matches
  playing.value = !still
  send()
})
onBeforeUnmount(() => {
  clearTimeout(timer)
  cancelAnimationFrame(frame)
})
</script>

<template>
  <svg class="house" viewBox="0 0 680 420" role="img" aria-label="A house at night with a garden sensor, a water pump, a bedside button, the bridge and a Home Assistant tablet">
    <defs>
      <linearGradient id="wall" x1="0" x2="1"><stop offset="0" stop-color="#fbeedd" /><stop offset="1" stop-color="#e6cdb6" /></linearGradient>
      <linearGradient id="roof" x1="0" x2="1"><stop offset="0" stop-color="#e8603c" /><stop offset="1" stop-color="#a83a20" /></linearGradient>
      <radialGradient id="shine"><stop offset="0" stop-color="#ffe9b0" stop-opacity=".95" /><stop offset="1" stop-color="#ffd27a" stop-opacity="0" /></radialGradient>
      <clipPath id="living"><rect x="190" y="298" width="166" height="122" /></clipPath>
    </defs>

    <!-- Trees -->
    <path d="M150 420c-34-6-52-46-34-84 6-40 30-66 48-66v150z" fill="#1c4a4b" />
    <path d="M520 420v-120c26-8 62 24 58 62 14 30-4 54-24 58z" fill="#1c4a4b" />

    <!-- House -->
    <path d="M430 40h34v70h-34z" fill="#8c3019" />
    <path d="M176 160h328v260H176z" fill="url(#wall)" />
    <path d="M340 34 536 156q8 10-6 12H150q-14-2-6-12z" fill="url(#roof)" />
    <path d="M150 168h380l-8 10H158z" fill="#7a2815" opacity=".55" />

    <!-- Bedroom, with the lights out -->
    <path d="M190 184h300v98H190z" fill="#2c4d57" />
    <path d="M190 184h300v14H190z" fill="#223f49" />
    <rect x="352" y="198" width="52" height="46" rx="3" fill="#16323c" />
    <path d="M378 198v46M352 221h52" stroke="#4d707a" stroke-width="3" />
    <circle cx="392" cy="210" r="5" fill="#ffeec2" />
    <path d="M196 238h8v44h-8z" fill="#8a5a3c" />
    <path d="M204 262h44v20h-44z" fill="#a46c49" transform="translate(48 0)" />
    <path d="M202 256h46v26h-46z" fill="#d9e6e4" />
    <path d="M202 256q24-12 46 4v10h-46z" fill="#e8603c" />
    <rect x="206" y="247" width="20" height="11" rx="5" fill="#fff" />
    <!-- Shelf with the bridge -->
    <path d="M428 242h54v6h-54z" fill="#a46c49" />

    <!-- Living room, with the lamp -->
    <path d="M190 298h166v122H190z" :fill="lamp ? '#ffd796' : '#3d5b60'" />
    <path d="M204 418v-40q0-10 10-10h70q10 0 10 10v40z" :fill="lamp ? '#2f7a78' : '#24494f'" />
    <path d="M196 390h16v28h-16zM286 390h16v28h-16z" :fill="lamp ? '#256462' : '#1c3b41'" />
    <circle v-if="lamp" cx="328" cy="340" r="92" fill="url(#shine)" clip-path="url(#living)" />
    <path d="M326 344h4v72h-4zM314 414h28v6h-28z" fill="#2a1d18" />
    <path d="M316 318h24l10 28h-44z" :fill="lamp ? '#fff4d4' : '#8fa3a2'" />

    <!-- Hall, with Home Assistant on the wall -->
    <path d="M370 298h120v122H370z" fill="#ffd9a3" />
    <path d="M370 404h120v16H370z" fill="#d79a66" />
    <rect x="376" y="312" width="108" height="66" rx="8" fill="#17272d" />
    <rect x="382" y="318" width="96" height="54" rx="4" :fill="updated ? '#d9f2ea' : '#fff'" />
    <text class="value" x="430" y="352" text-anchor="middle">{{ updated ? now.after : now.before }}</text>

    <!-- Garden, left: the sensor -->
    <path d="M22 420c-4-26 4-40 14-44 4 16 6 28 4 44zM36 420c0-22 14-36 26-36-2 18-8 30-18 36zM104 420c-10-16-8-34 0-46 12 10 14 32 10 46z" fill="#3f8f77" />
    <path d="M72 372h5v48h-5z" fill="#dfe9e7" />
    <g :class="{ asleep: !awake(0) }">
      <circle class="glow" cx="74" cy="360" r="34" />
      <rect x="56" y="342" width="37" height="34" rx="7" fill="#f6fbfa" />
      <path d="M56 364h37v5q0 7-7 7H63q-7 0-7-7z" fill="#c9d8d6" />
      <circle class="led" cx="74" cy="355" r="5" />
      <text class="zzz" x="96" y="338">z z</text>
    </g>

    <!-- Garden, right: the pump -->
    <path d="M578 372h56l-5 48h-46z" fill="#7b5238" />
    <path d="M577 384h58M580 406h52" stroke="#4e3322" stroke-width="4" />
    <path d="M578 372h56v6h-56z" fill="#9c6b49" />
    <path d="M632 392h18v10" fill="none" stroke="#c9d8d6" stroke-width="6" />
    <path v-if="water" class="water" d="M650 404v16" />
    <g :class="{ asleep: !awake(1) }">
      <circle class="glow" cx="606" cy="356" r="34" />
      <rect x="588" y="340" width="37" height="32" rx="7" fill="#f6fbfa" />
      <path d="M588 360h37v5q0 7-7 7h-23q-7 0-7-7z" fill="#c9d8d6" />
      <circle class="led" cx="606" cy="352" r="5" />
      <text class="zzz" x="626" y="336">z z</text>
    </g>

    <!-- The button by the bed -->
    <g :class="{ asleep: !awake(2) }">
      <circle class="glow" cx="273" cy="255" r="26" />
      <path d="M259 262q0-14 14-14t14 14z" fill="#f6fbfa" />
      <circle class="led" cx="273" cy="256" r="4" />
      <text class="zzz" x="284" y="244">z z</text>
    </g>

    <!-- The bridge -->
    <circle cx="456" cy="222" r="36" fill="url(#shine)" opacity=".45" />
    <rect x="441" y="204" width="30" height="38" rx="4" fill="#12262d" />
    <path d="M446 209v7h5v-7h5v7h5v-7h5v7" fill="none" stroke="#ffb38f" stroke-width="2" />
    <rect x="448" y="221" width="16" height="13" rx="2" fill="#dbe7e5" />
    <g v-if="step.held">
      <circle cx="478" cy="204" r="12" fill="#ffd27a" />
      <text class="count" x="478" y="210" text-anchor="middle">1</text>
    </g>

    <path class="route" :d="path(curve)" />
    <g v-if="!updated" :transform="`translate(${packet[0]} ${packet[1]})`">
      <g class="packet">
        <rect :x="-step.packet.length * 5 - 11" y="-16" :width="step.packet.length * 10 + 22" height="32" rx="16" fill="#fff" />
        <text y="6.5" text-anchor="middle">{{ step.packet }}</text>
      </g>
    </g>
  </svg>

  <div class="panel">
    <div class="tabs">
      <button v-for="(s, i) in stories" :key="s.name" type="button" :aria-pressed="i === story" @click="show(i, 0, playing)">
        {{ s.name }}
      </button>
      <button type="button" class="play" @click="toggle">{{ playing ? 'Pause' : 'Play' }}</button>
    </div>
    <ol>
      <li v-for="(s, i) in now.steps" :key="`${story}-${i}`" :aria-current="i === at ? 'step' : undefined">
        <button type="button" @click="show(story, i)">{{ s.text }}</button>
      </li>
    </ol>
  </div>
</template>

<style scoped>
.house {
  display: block;
  width: 100%;
  overflow: visible;
}
text {
  font-family: var(--vp-font-family-base);
  font-weight: 650;
}
.value {
  font-size: 21px;
  fill: #12282f;
}
.count {
  font-size: 17px;
  fill: #12282f;
}
.packet {
  font-size: 18px;
  fill: #12282f;
}
.route {
  fill: none;
  stroke: #ffcdb8;
  stroke-width: 3;
  stroke-dasharray: 1 9;
  stroke-linecap: round;
}
.led {
  fill: #ff6a3d;
}
.glow {
  fill: #ffb27f;
  opacity: 0.4;
}
.zzz {
  display: none;
  font-size: 17px;
  fill: #b9d0d3;
}
.asleep .led {
  fill: #8fa3a2;
}
.asleep .glow {
  display: none;
}
.asleep .zzz {
  display: block;
}
.water {
  fill: none;
  stroke: #8fd6e8;
  stroke-width: 6;
  stroke-linecap: round;
  stroke-dasharray: 5 7;
  animation: pour 0.5s linear infinite;
}
@keyframes pour {
  to { stroke-dashoffset: -12; }
}
.panel {
  position: relative;
  grid-column: 1 / -1;
  padding: 22px 0 clamp(28px, 4vw, 44px);
}
.panel::before {
  /* The ground, over the full width of the page. */
  content: '';
  position: absolute;
  inset: 0 -50vw;
  background: #0b1b21;
}
.tabs,
ol {
  position: relative;
}
.tabs {
  display: flex;
  flex-wrap: wrap;
  gap: 8px;
}
button {
  min-height: 44px;
  text-align: left;
  color: inherit;
}
.tabs button {
  padding: 0 18px;
  border-radius: 22px;
  background: #1d3a43;
  font-weight: 600;
}
.tabs button[aria-pressed='true'] {
  background: #ffcdb8;
  color: #12282f;
}
.tabs .play {
  background: none;
  color: #ffcdb8;
}
button:focus-visible {
  outline: 3px solid #ffcdb8;
  outline-offset: 2px;
}
ol {
  display: grid;
  gap: 4px 28px;
  margin-top: 16px;
}
li button {
  position: relative;
  width: 100%;
  height: 100%;
  padding: 10px 0 10px 24px;
  color: #a9c0c5;
  display: flex;
  line-height: 1.45;
}
li button::before {
  content: '';
  position: absolute;
  left: 2px;
  top: 16px;
  width: 11px;
  height: 11px;
  border-radius: 50%;
  background: #3a5b65;
}
li[aria-current] button {
  color: #fff;
}
li[aria-current] button::before {
  background: #ff7d53;
}
@media (min-width: 860px) {
  ol {
    grid-auto-flow: column;
    grid-auto-columns: minmax(0, 1fr);
  }
}
@media (max-width: 859px) {
  /* The drawing shrinks here, so its text has to grow. */
  .packet {
    transform: scale(1.4);
  }
  .zzz {
    font-size: 24px;
  }
  .value {
    font-size: 23px;
  }
  ol {
    min-height: 236px;
    align-content: start;
  }
}
@media (prefers-reduced-motion: reduce) {
  .water {
    animation: none;
  }
}
</style>
