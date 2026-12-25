<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'

// A battery device and its bridge, one step after the other. "arrives" is when the packet of
// the step reaches its goal, and what it carries shows up there.
const STEPS = [
  { name: 'sleep', ms: 2800, arrives: 0, text: 'The device sleeps most of the time, to save its battery.' },
  { name: 'report', ms: 3200, arrives: 1400, text: 'It wakes and sends a reading over ESP-NOW, without joining Wi-Fi.' },
  { name: 'deliver', ms: 3200, arrives: 1100, text: 'The bridge passes the reading on to Home Assistant over MQTT.' },
  { name: 'change', ms: 4200, arrives: 1500, text: 'You change a setting. The device is asleep, so the bridge keeps the change.' },
  { name: 'pick-up', ms: 4200, arrives: 2500, text: 'When the device next wakes, it gets the change.' },
]
const READINGS = ['22.4', '22.6', '22.5', '22.3']
const INTERVALS = ['5 min', '10 min']

const step = ref(0)
const round = ref(0)
const arrived = ref(true)
const playing = ref(false)
let timers: ReturnType<typeof setTimeout>[] = []

const name = computed(() => STEPS[step.value].name)
const awake = computed(() => name.value === 'report' || name.value === 'pick-up')
// The bridge sends on what it has got, and holds a change until the device wakes.
const waiting = computed(() =>
  name.value === 'change' ? arrived.value : name.value === 'pick-up' && !arrived.value,
)

const sent = computed(() => READINGS[(round.value + 1) % READINGS.length])
const shown = computed(() =>
  step.value > 2 || (step.value === 2 && arrived.value) ? sent.value : READINGS[round.value % READINGS.length],
)
const before = computed(() => INTERVALS[round.value % 2])
const after = computed(() => INTERVALS[(round.value + 1) % 2])
const wanted = computed(() => (step.value > 2 ? after.value : before.value))
const used = computed(() => (name.value === 'pick-up' && arrived.value ? after.value : before.value))

function stopTimers() {
  timers.forEach(clearTimeout)
  timers = []
}

function show(index: number) {
  stopTimers()
  if (index === STEPS.length) round.value++
  step.value = index % STEPS.length
  const { ms, arrives } = STEPS[step.value]
  arrived.value = arrives === 0 || matchMedia('(prefers-reduced-motion: reduce)').matches
  if (!arrived.value) timers.push(setTimeout(() => (arrived.value = true), arrives))
  if (playing.value) timers.push(setTimeout(() => show(step.value + 1), ms))
}

function choose(index: number) {
  playing.value = false
  show(index)
}

function toggle() {
  playing.value = !playing.value
  if (playing.value) {
    show(step.value + 1)
  } else {
    stopTimers()
    arrived.value = true
  }
}

onMounted(() => {
  if (matchMedia('(prefers-reduced-motion: reduce)').matches) return
  playing.value = true
  show(0)
})
onBeforeUnmount(stopTimers)
</script>

<template>
  <figure class="flow" :class="{ playing }">
    <div
      class="row"
      role="img"
      aria-label="A device exchanges short packets with the bridge over ESP-NOW. The bridge talks to Home Assistant over MQTT."
    >
      <div class="node device" :class="{ on: awake }">
        <div class="tile">
          <span v-if="name === 'report'" class="wave" />
          <span v-if="name === 'pick-up'" class="wave" />
          <svg viewBox="0 0 40 40">
            <path d="M12 11V7h5v4h5V7h5v4" />
            <rect x="8" y="11" width="24" height="20" rx="3" />
            <path d="M4 16h4m-4 5h4m-4 5h4m24-10h4m-4 5h4m-4 5h4" />
            <rect class="chip" x="13" y="16" width="9" height="9" rx="1.5" />
            <circle class="led" cx="27" cy="26" r="1.8" />
          </svg>
          <Transition name="fade">
            <span v-if="!awake" class="zzz"><i>z</i><i>z</i></span>
          </Transition>
        </div>
        <b>Device</b>
        <span class="state">{{ awake ? 'awake' : 'asleep' }}</span>
        <span class="state">every {{ used }}</span>
      </div>

      <div class="link air">
        <span class="kind">ESP-NOW</span>
        <span v-if="name === 'report'" class="packet right late">{{ sent }}°</span>
        <template v-if="name === 'pick-up'">
          <span class="packet right late dot" />
          <span class="packet left later">{{ after }}</span>
        </template>
      </div>

      <div class="node bridge" :class="{ on: name === 'report' && arrived }">
        <div class="tile">
          <svg viewBox="0 0 40 40">
            <path d="M28 21V10" />
            <path d="M24.5 13.5a5 5 0 0 1 0-7m7 0a5 5 0 0 1 0 7M21.6 16a9 9 0 0 1 0-12m12.8 0a9 9 0 0 1 0 12" />
            <rect x="5" y="21" width="30" height="12" rx="3" />
            <path d="M22 27h8" />
            <circle class="led" cx="11" cy="27" r="1.8" />
          </svg>
          <Transition name="pop">
            <span v-if="waiting" class="waiting">{{ after }}</span>
          </Transition>
        </div>
        <b>Bridge</b>
        <span class="state">{{ waiting ? '1 waiting' : 'always on' }}</span>
      </div>

      <div class="link">
        <span class="kind">MQTT</span>
        <span v-if="name === 'deliver'" class="packet right">{{ sent }}°</span>
        <span v-if="name === 'change'" class="packet left late">{{ after }}</span>
      </div>

      <div class="node ha">
        <div class="tile">
          <div class="entity" :class="{ on: name === 'deliver' && arrived }">
            <svg viewBox="0 0 16 16"><path d="M6 9.3V3.5a2 2 0 0 1 4 0v5.8a3.2 3.2 0 1 1-4 0zM8 6v5" /></svg>
            <span class="label">Temperature</span>
            <span class="value">
              <Transition name="roll"><span :key="shown">{{ shown }} °C</span></Transition>
            </span>
          </div>
          <div class="entity" :class="{ on: name === 'change' }">
            <svg viewBox="0 0 16 16"><circle cx="8" cy="8" r="5.8" /><path d="M8 4.8V8l2.2 1.5" /></svg>
            <span class="label">Interval</span>
            <span class="value">
              <Transition name="roll"><span :key="wanted">{{ wanted }}</span></Transition>
            </span>
          </div>
        </div>
        <b>Home Assistant</b>
      </div>
    </div>

    <figcaption>
      <button type="button" class="play" :aria-label="playing ? 'Pause' : 'Play'" @click="toggle">
        <svg viewBox="0 0 16 16">
          <path v-if="playing" d="M5 3.5v9M11 3.5v9" />
          <path v-else class="full" d="M5 3.2v9.6l7.5-4.8z" />
        </svg>
      </button>
      <span class="text">{{ STEPS[step].text }}</span>
      <span class="steps">
        <button
          v-for="(s, i) in STEPS"
          :key="s.name"
          type="button"
          :class="{ done: i < step, now: i === step }"
          :aria-label="`Step ${i + 1}: ${s.text}`"
          :aria-current="i === step ? 'step' : undefined"
          @click="choose(i)"
        >
          <i :style="{ animationDuration: `${s.ms}ms` }" />
        </button>
      </span>
    </figcaption>
  </figure>
</template>

<style scoped>
.flow {
  --tile: 72px;
  --line: var(--vp-c-border);
  --quiet: var(--vp-c-text-2);
  --accent: var(--vp-c-brand-1);
  --ease: cubic-bezier(0.5, 0, 0.2, 1);
  margin: 32px 0 36px;
  font-size: 14px;
  line-height: 20px;
}
svg {
  fill: none;
  stroke: currentColor;
  stroke-linecap: round;
  stroke-linejoin: round;
}

.row {
  display: grid;
  grid-template-columns: auto minmax(0, 1fr) auto minmax(0, 1fr) auto;
}
.node {
  position: relative;
  z-index: 1; /* packets come out from behind the tiles */
  display: grid;
  justify-items: center;
  align-content: start;
  text-align: center;
}
.device,
.bridge {
  width: 88px;
}
.tile {
  position: relative;
  display: grid;
  place-items: center;
  width: var(--tile);
  height: var(--tile);
  margin-bottom: 10px;
  border: 1px solid var(--line);
  border-radius: 16px;
  background: var(--vp-c-bg);
  box-shadow: 0 1px 2px rgb(0 0 0 / 0.05), 0 4px 12px rgb(0 0 0 / 0.04);
  transition: border-color 0.4s;
}
.on > .tile {
  border-color: var(--accent);
}
.tile > svg {
  width: 44px;
  stroke-width: 1.6;
  color: var(--vp-c-text-1);
  transition: opacity 0.5s;
}
.device:not(.on) .tile > svg {
  opacity: 0.4;
}
.chip {
  fill: var(--vp-c-default-soft);
}
.led {
  stroke: none;
  fill: var(--vp-c-text-3);
  transition: fill 0.3s;
}
.device.on .led,
.bridge .led {
  fill: #18a058;
}
.node b {
  font-weight: 600;
  white-space: nowrap;
}
.state {
  color: var(--quiet);
  font-size: 13px;
  line-height: 18px;
  white-space: nowrap;
}

.zzz {
  position: absolute;
  top: 5px;
  right: 9px;
  color: var(--quiet);
  font-size: 12px;
  font-weight: 600;
  line-height: 1;
}
.zzz i {
  display: inline-block;
  font-style: normal;
}
.zzz i + i {
  font-size: 15px;
  transform: translateY(-3px);
}
.playing .zzz {
  animation: breathe 2.8s ease-in-out infinite;
}
.wave {
  position: absolute;
  inset: 0;
  border: 1.5px solid var(--accent);
  border-radius: inherit;
  animation: wave 1.1s 0.35s ease-out both;
}

.ha .tile {
  align-content: center;
  gap: 3px;
  width: 204px;
  padding: 0 6px;
}
.entity {
  display: flex;
  align-items: center;
  gap: 8px;
  width: 100%;
  padding: 4px 8px;
  border-radius: 8px;
  transition: background-color 0.5s;
}
.entity.on {
  background: var(--vp-c-brand-soft);
}
.entity svg {
  flex: none;
  width: 16px;
  stroke-width: 1.4;
  color: var(--accent);
}
.label {
  color: var(--quiet);
}
.value {
  position: relative;
  display: grid;
  justify-items: end;
  margin-left: auto;
  overflow: hidden;
  font-weight: 600;
  font-variant-numeric: tabular-nums;
  white-space: nowrap;
}
.value > span {
  grid-area: 1 / 1;
}

.link {
  position: relative;
  height: var(--tile);
  margin-inline: -8px; /* the tiles are narrower than their texts */
  container-type: inline-size;
}
.link + .ha {
  margin-left: 8px;
}
.link::before {
  content: '';
  position: absolute;
  top: 50%;
  width: 100%;
  border-top: 1.5px solid var(--line);
}
.air::before {
  border-top: 2px dotted var(--vp-c-text-3);
}
.kind {
  position: absolute;
  top: calc(50% - 38px);
  width: 100%;
  color: var(--quiet);
  font-size: 13px;
  text-align: center;
}
.packet {
  position: absolute;
  top: calc(50% - 11px);
  left: 0;
  min-width: 22px;
  padding: 0 9px;
  border-radius: 11px;
  background: var(--vp-c-brand-3);
  color: #fff;
  font-size: 12px;
  font-weight: 600;
  font-variant-numeric: tabular-nums;
  line-height: 22px;
  white-space: nowrap;
  animation: fly 1.1s var(--ease) both;
}
.packet.dot {
  top: calc(50% - 5px);
  min-width: 0;
  width: 10px;
  height: 10px;
  padding: 0;
}
.packet.left {
  animation-direction: reverse;
  animation-timing-function: cubic-bezier(0.8, 0, 0.5, 1);
}
.late {
  animation-delay: 0.35s;
}
.later {
  animation-delay: 1.45s;
}

.waiting {
  position: absolute;
  top: -11px;
  right: -18px;
  padding: 0 9px;
  border: 2px solid var(--vp-c-bg);
  border-radius: 13px;
  background: var(--vp-c-brand-3);
  color: #fff;
  font-size: 12px;
  font-weight: 600;
  line-height: 22px;
  white-space: nowrap;
}

figcaption {
  display: flex;
  align-items: center;
  gap: 8px;
  margin-top: 18px;
  color: var(--vp-c-text-1);
}
.text {
  flex: 1;
  min-width: 0;
}
button {
  cursor: pointer;
}
button:focus-visible {
  outline: 2px solid var(--accent);
  outline-offset: 2px;
  border-radius: 6px;
}
.play {
  display: grid;
  place-items: center;
  flex: none;
  width: 32px;
  height: 32px;
  margin-left: -8px;
  border-radius: 8px;
  color: var(--quiet);
}
.play:hover {
  background: var(--vp-c-default-soft);
  color: var(--vp-c-text-1);
}
.play svg {
  width: 16px;
  stroke-width: 2.2;
}
.play .full {
  fill: currentColor;
  stroke-width: 1.2;
}
.steps {
  display: flex;
  flex: none;
}
.steps button {
  width: 28px;
  height: 32px;
  padding: 0 2px;
}
.steps button::before,
.steps i {
  display: block;
  height: 3px;
  border-radius: 2px;
}
.steps button::before {
  content: '';
  background: var(--line);
}
.steps button:hover::before {
  background: var(--vp-c-text-3);
}
.steps i {
  margin-top: -3px;
  background: var(--accent);
  transform: scaleX(0);
  transform-origin: left;
}
.steps .done i,
.steps .now i {
  transform: none;
}
.playing .now i {
  animation: fill linear both;
}

.fade-enter-active,
.fade-leave-active {
  transition: opacity 0.4s;
}
.fade-enter-from,
.fade-leave-to {
  opacity: 0;
}
.pop-enter-active,
.pop-leave-active {
  transition: opacity 0.25s, transform 0.35s var(--ease);
}
.pop-enter-from,
.pop-leave-to {
  opacity: 0;
  transform: translateY(8px) scale(0.8);
}
.roll-enter-active,
.roll-leave-active {
  transition: opacity 0.35s, transform 0.45s var(--ease);
}
.roll-enter-from {
  opacity: 0;
  transform: translateY(100%);
}
.roll-leave-to {
  opacity: 0;
  transform: translateY(-100%);
}

/* From behind one tile to behind the next one */
@keyframes fly {
  from {
    transform: translateX(-100%);
  }
  to {
    transform: translateX(100cqw);
  }
}
@keyframes wave {
  from {
    opacity: 0.8;
  }
  to {
    opacity: 0;
    transform: scale(1.35);
  }
}
@keyframes breathe {
  50% {
    opacity: 0.35;
  }
}
@keyframes fill {
  from {
    transform: scaleX(0);
  }
}

@media (max-width: 640px) {
  .flow {
    --tile: 60px;
  }
  .row {
    padding-top: 24px;
  }
  .device,
  .bridge {
    width: 72px;
  }
  .tile > svg {
    width: 38px;
  }
  .zzz {
    top: 3px;
    right: 5px;
  }
  .link {
    margin-inline: -4px;
  }
  .link + .ha {
    margin-left: 4px;
  }
  /* Above the tiles, because the space between them is short */
  .kind {
    top: -28px;
    left: 50%;
    width: auto;
    font-size: 12px;
    white-space: nowrap;
    transform: translateX(-50%);
  }
  .ha .tile {
    width: 100px;
    padding: 0 4px;
  }
  .entity {
    gap: 4px;
    padding: 3px 6px;
    font-size: 13px;
  }
  .label {
    display: none;
  }
  .packet,
  .waiting {
    padding: 0 7px;
    font-size: 11px;
  }
  .waiting {
    top: -8px;
    right: -14px;
    line-height: 18px;
  }
  figcaption {
    flex-wrap: wrap;
  }
  .text {
    order: -1;
    flex-basis: 100%;
    min-height: 40px; /* two lines, so that the page doesn't jump */
  }
  .steps {
    margin-left: auto;
  }
}
@media (prefers-reduced-motion: reduce) {
  .packet,
  .wave {
    display: none;
  }
  .flow *,
  .flow *::before {
    animation: none !important;
    transition: none !important;
  }
}
</style>
