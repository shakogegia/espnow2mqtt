<script setup lang="ts">
import { onBeforeUnmount, onMounted, ref } from 'vue'

// What happens when a battery device wakes, one step after the other.
const STEPS = [
  { name: 'asleep', ms: 1800 },
  { name: 'report', ms: 1000 }, // device to bridge
  { name: 'answer', ms: 1000 }, // bridge to device, and on to Home Assistant
  { name: 'shown', ms: 1600 },
]
const READINGS = ['22.4', '22.6', '22.5', '22.3']

const step = ref(0)
const reading = ref(0)
const playing = ref(false)
let timer: ReturnType<typeof setTimeout> | undefined

function next() {
  timer = setTimeout(() => {
    step.value = (step.value + 1) % STEPS.length
    if (is('shown')) reading.value = (reading.value + 1) % READINGS.length
    next()
  }, STEPS[step.value].ms)
}

function is(name: string) {
  return STEPS[step.value].name === name
}

function toggle() {
  playing.value = !playing.value
  if (playing.value) next()
  else {
    clearTimeout(timer)
    step.value = 0
  }
}

onMounted(() => {
  if (!matchMedia('(prefers-reduced-motion: reduce)').matches) toggle()
})
onBeforeUnmount(() => clearTimeout(timer))
</script>

<template>
  <figure class="flow">
    <div
      class="row"
      role="img"
      aria-label="A device sends a reading to the bridge over ESP-NOW. The bridge sends it to Home Assistant over MQTT."
    >
      <div class="node" :class="{ on: is('report') || is('answer') }">
        <b>Device</b>
        <span>{{ is('report') || is('answer') ? 'awake' : 'asleep' }}</span>
      </div>
      <div class="link">
        <span>ESP-NOW</span>
        <i v-if="is('report')" />
        <i v-if="is('answer')" class="back" />
      </div>
      <div class="node" :class="{ on: is('answer') }">
        <b>Bridge</b>
        <span>ESP32</span>
      </div>
      <div class="link">
        <span>MQTT</span>
        <i v-if="is('answer')" />
      </div>
      <div class="node" :class="{ on: is('shown') }">
        <b>Home Assistant</b>
        <span>{{ READINGS[reading] }} °C</span>
      </div>
    </div>
    <figcaption>
      A device wakes, sends its reading and sleeps again.
      <button type="button" @click="toggle">{{ playing ? 'Stop' : 'Play' }}</button>
    </figcaption>
  </figure>
</template>

<style scoped>
.flow {
  margin: 28px 0;
  font-size: 14px;
  line-height: 1.35;
}
.row {
  display: grid;
  grid-template-columns: auto minmax(0, 1fr) auto minmax(0, 1fr) auto;
  align-items: center;
}
.node {
  padding: 10px 12px;
  border: 1px solid var(--vp-c-border);
  border-radius: 6px;
  text-align: center;
  transition: border-color 0.3s, background-color 0.3s;
}
.node.on {
  border-color: var(--vp-c-brand-1);
  background: var(--vp-c-brand-soft);
}
.node b {
  display: block;
  font-weight: 600;
}
.node span,
figcaption {
  color: var(--vp-c-text-2);
}
.node span {
  font-variant-numeric: tabular-nums;
}
.link {
  position: relative;
  height: 1px;
  background: var(--vp-c-border);
}
.link span {
  position: absolute;
  bottom: 8px;
  width: 100%;
  color: var(--vp-c-text-2);
  font-size: 13px;
  text-align: center;
}
.link i {
  position: absolute;
  top: -4px;
  width: 9px;
  height: 9px;
  border-radius: 50%;
  background: var(--vp-c-brand-1);
  animation: fly 0.9s ease-in-out both;
}
.link .back {
  animation-direction: reverse;
}
@keyframes fly {
  from {
    left: 0;
  }
  to {
    left: calc(100% - 9px);
  }
}
figcaption {
  margin-top: 10px;
}
button {
  padding: 4px 6px;
  color: var(--vp-c-brand-1);
  font-weight: 500;
}
button:hover {
  text-decoration: underline;
}
@media (max-width: 520px) {
  .node {
    padding: 8px;
    font-size: 13px;
  }
  .node:last-child {
    max-width: 84px;
  }
  .link span {
    font-size: 11px;
  }
}
</style>
