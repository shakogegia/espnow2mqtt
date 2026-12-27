<script setup lang="ts">
import { computed, nextTick, onMounted, ref, shallowRef } from 'vue'
import { withBase } from 'vitepress'
import type { Link, Result, Todo } from './convert'

// The config can have passwords in it. So it stays on this page: nothing here sends or stores it.

const EXAMPLE = `esphome:
  name: garden
  friendly_name: Garden

esp32:
  variant: esp32

wifi:
  ssid: !secret wifi_ssid
  password: !secret wifi_password

api:

ota:
  - platform: esphome

time:
  - platform: homeassistant

i2c:
  sda: GPIO21
  scl: GPIO22

sensor:
  - platform: sht3xd
    temperature:
      name: Temperature
      id: temperature
    humidity:
      name: Humidity

  - platform: wifi_signal
    name: Wi-Fi signal

binary_sensor:
  - platform: gpio
    pin: GPIO4
    name: Button
    on_press:
      # The lamp at the door
      - homeassistant.action:
          action: light.toggle
          data:
            entity_id: light.door
      - homeassistant.event:
          event: esphome.garden_button
`

const code = shallowRef<typeof import('./convert')>()
const broken = ref(false)
const updateKey = ref<string>()
onMounted(async () => {
  try {
    code.value = await import('./convert')
    updateKey.value = code.value.keyFrom(location.hash)
  } catch {
    broken.value = true
  }
})

const before = ref('')
const result = computed<Result | undefined>(() => {
  if (!code.value || !before.value.trim()) return
  try {
    return code.value.convert(before.value, updateKey.value)
  } catch {
    return {
      problem: { text: 'This page can’t change this config. Change it by hand.', link: { text: 'Change the config', page: 'esphome#change' } },
      text: '',
      changes: [],
      todos: [],
      asks: false,
    }
  }
})
const nothing = computed(() => result.value && !result.value.problem && !result.value.changes.length)
const done = computed(() => (result.value && !result.value.problem && result.value.changes.length ? result.value : undefined))
const summary = computed(() => {
  const { changes, todos } = done.value ?? { changes: [], todos: [] }
  if (!changes.length) return ''
  if (!todos.length) return 'Your new config is ready.'
  return `Your new config is almost ready. ${todos.length === 1 ? 'One thing is' : `${todos.length} things are`} left for you.`
})

const rows = computed(() => {
  if (!done.value) return []
  let line = 0
  return code.value!.compare(before.value, done.value.text).map((row) => ({ ...row, line: row.sign === '-' ? undefined : ++line }))
})
const marked = computed(() => new Set(done.value?.todos.map((todo) => todo.line)))

const box = ref<HTMLElement>()
function show(line: number) {
  const row = box.value?.querySelector<HTMLElement>(`[data-line="${line}"]`)
  if (!row || !box.value) return
  box.value.scrollTop = row.offsetTop - box.value.clientHeight / 3
  box.value.scrollIntoView({ block: 'nearest' })
  row.focus({ preventScroll: true })
}

const copied = ref<'' | 'yes' | 'no'>('')
async function copy() {
  try {
    await navigator.clipboard.writeText(done.value!.text)
    copied.value = 'yes'
  } catch {
    copied.value = 'no'
  }
  setTimeout(() => (copied.value = ''), 4000)
}

const field = ref<HTMLTextAreaElement>()
async function fill(text: string) {
  before.value = text
  await nextTick()
  field.value!.scrollTop = 0
  if (!text) field.value!.focus()
}

/** The parts of a text, where every second one is code */
const parts = (text: string) => text.split('`')
const href = (link: Link) => withBase(`/${link.page}`)
const key = (todo: Todo) => `${todo.line} ${todo.text}`
</script>

<template>
  <div class="convert">
    <label for="convert-before">Your config on Wi-Fi</label>
    <!-- A spelling checker can send the text to a server. -->
    <textarea
      id="convert-before"
      ref="field"
      v-model="before"
      rows="12"
      placeholder="Paste the YAML of your device here"
      autocomplete="off"
      autocapitalize="off"
      autocorrect="off"
      spellcheck="false"
      translate="no"
      data-gramm="false"
    ></textarea>
    <div class="buttons">
      <button v-if="!before" type="button" class="flash-button quiet" @click="fill(EXAMPLE)">Try an example</button>
      <button v-else type="button" class="flash-button quiet" @click="fill('')">Clear</button>
    </div>
    <p v-if="updateKey" class="small">
      The ESP-NOW page of your Home Assistant gave this page its public key for updates. An ESP32 gets it in its config.
      <button type="button" class="line" @click="updateKey = undefined">Leave it out</button>
    </p>
    <p v-if="broken" class="note bad">A part of this page didn’t load. Load the page again.</p>

    <div aria-live="polite">
      <p v-if="result?.problem" class="note bad">
        <strong v-if="result.problem.line">Line {{ result.problem.line }}: </strong>
        <template v-for="(part, i) in parts(result.problem.text)" :key="i"><code v-if="i % 2">{{ part }}</code><template v-else>{{ part }}</template></template>
        <a v-if="result.problem.link" :href="href(result.problem.link)" target="_blank">{{ result.problem.link.text }}</a>
      </p>
      <p v-else-if="nothing" class="note">There is nothing to change in this config.</p>
      <p v-else-if="summary" class="summary">{{ summary }}</p>
    </div>

    <template v-if="done">
      <p v-if="done.stay" class="note bad">
        <template v-for="(part, i) in parts(done.stay)" :key="i"><code v-if="i % 2">{{ part }}</code><template v-else>{{ part }}</template></template>
      </p>

      <div v-if="done.todos.length" class="note">
        <p><strong>You still have to do this</strong></p>
        <ul>
          <li v-for="todo in done.todos" :key="key(todo)">
            <button v-if="todo.line" type="button" class="line" @click="show(todo.line)">Line {{ todo.line }}</button>
            <template v-for="(part, i) in parts(todo.text)" :key="i"><code v-if="i % 2">{{ part }}</code><template v-else>{{ part }}</template></template>
            {{ ' ' }}<a v-if="todo.link" :href="href(todo.link)" target="_blank">{{ todo.link.text }}</a>
          </li>
        </ul>
      </div>

      <div class="head">
        <strong>Your config for the bridge</strong>
        <button type="button" class="flash-button" @click="copy">{{ copied === 'yes' ? 'Copied' : 'Copy' }}</button>
      </div>
      <p v-if="copied === 'no'" class="small">Your browser didn’t allow that.</p>
      <p class="small">Red lines are gone, and green lines are new. The copy has only the new config.</p>
      <div ref="box" class="diff" tabindex="0" role="region" aria-label="Your config for the bridge" translate="no">
        <div class="rows">
          <div
            v-for="(row, i) in rows"
            :key="i"
            class="row"
            :class="{ gone: row.sign === '-', new: row.sign === '+', todo: row.line && marked.has(row.line) }"
            :data-line="row.line"
            :tabindex="row.line && marked.has(row.line) ? -1 : undefined"
          ><span class="number" aria-hidden="true">{{ row.line }}</span><span class="sign">{{ row.sign }}</span><span>{{ row.text }}</span></div>
        </div>
      </div>

      <p class="changes"><strong>What changed</strong></p>
      <ul>
        <li v-for="change in done.changes" :key="change">
          <template v-for="(part, i) in parts(change)" :key="i"><code v-if="i % 2">{{ part }}</code><template v-else>{{ part }}</template></template>
        </li>
      </ul>
      <p v-if="done.asks">
        When the device first runs an action or reads a state, the ESP-NOW page in Home Assistant asks if you allow it.
        <a :href="withBase('/device-actions')" target="_blank">Let a device run actions</a>
      </p>
    </template>
  </div>
</template>

<style scoped>
.convert {
  margin: 24px 0 40px;
}
label {
  display: block;
  margin-bottom: 8px;
  font-weight: 600;
}
textarea {
  display: block;
  width: 100%;
  min-height: 160px;
  padding: 12px;
  border: 1px solid var(--vp-c-border);
  border-radius: 6px;
  background: var(--vp-c-bg);
  color: var(--vp-c-text-1);
  /* A phone zooms in on a field with smaller text. */
  font: 16px/1.5 var(--vp-font-family-mono);
  white-space: pre;
  resize: vertical;
}
textarea:focus-visible,
.diff:focus-visible {
  outline: 2px solid var(--vp-c-brand-1);
  outline-offset: 1px;
}
.buttons {
  margin-top: 12px;
}
.summary {
  margin: 28px 0 16px;
  font-size: 20px;
  font-weight: 600;
}
.note {
  margin: 16px 0;
  padding: 12px 16px;
  border-radius: 6px;
  background: var(--vp-c-warning-soft);
}
.note.bad {
  background: var(--vp-c-danger-soft);
}
.note p {
  margin: 0;
}
.note ul {
  margin: 8px 0 0;
}
.line {
  margin-right: 6px;
  color: var(--vp-c-brand-1);
  font-weight: 600;
  text-decoration: underline;
  text-underline-offset: 2px;
}
.head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  margin-top: 24px;
}
.vp-doc .small {
  margin: 4px 0 12px;
  color: var(--vp-c-text-2);
  font-size: 14px;
}
.diff {
  position: relative;
  max-height: 60vh;
  overflow: auto;
  border-radius: 8px;
  background: var(--vp-code-block-bg);
  font: 13px/1.6 var(--vp-font-family-mono);
}
.rows {
  width: max-content;
  min-width: 100%;
  padding: 12px 0;
}
.row {
  min-height: 1.6em;
  padding-right: 16px;
  white-space: pre;
}
.row:focus {
  outline: none;
}
.number,
.sign {
  display: inline-block;
  color: var(--vp-c-text-2);
  text-align: right;
  user-select: none;
}
.number {
  width: 32px;
}
.sign {
  width: 20px;
  padding-right: 8px;
}
.gone {
  background: var(--vp-code-line-diff-remove-color);
}
.new {
  background: var(--vp-code-line-diff-add-color);
}
.todo {
  background: var(--vp-c-warning-soft);
  box-shadow: inset 4px 0 var(--vp-c-warning-1);
}
.changes {
  margin-bottom: 8px;
}
@media (min-width: 768px) {
  textarea {
    font-size: 14px;
  }
}
</style>
