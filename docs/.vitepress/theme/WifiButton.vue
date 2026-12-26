<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref, shallowRef } from 'vue'
import type { ImprovSerial } from '@improv-wifi/serial-sdk/dist/serial'
import type { Ssid } from '@improv-wifi/serial-sdk/dist/const'
import { cleanLine, lastReason, logReader, refusals } from './boardLog'

// Gives a bridge its Wi-Fi over USB with Improv, the same protocol that the installer uses. It installs nothing.

const BAUD_RATE = 115200
const BRIDGE = 'shakogegia.espnow2mqtt'
// A board that was just plugged in may still be starting.
const ANSWER_TIMEOUT = 10_000
// The bridge gives up by itself, after 90 seconds at most. This is for one that stops answering.
const CONNECT_TIMEOUT = 120_000
const LOG_LINES = 300
const OTHER = '\0other'
// The states of Improv
enum State {
  STOPPED = 0,
  PROVISIONED = 4,
}

type Step = 'loading' | 'unsupported' | 'idle' | 'opening' | 'form' | 'connecting' | 'connected' | 'failed' | 'error'
const state = ref<Step>('loading')
const error = ref('')
const alreadyConnected = ref(false)
const version = ref('')
// Since 0.4.1, a bridge that can't connect tries again with less power.
const old = computed(() => /^0\.([0-3]\.|4\.0$)/.test(version.value))

// null when the board can't list networks
const networks = ref<Ssid[] | null>()
const chosen = ref('')
const typed = ref('')
const password = ref('')
// People can only find a typing error if they see it. Browsers also fill in saved passwords if the field hides them.
const showPassword = ref(true)
const ssid = computed(() => (chosen.value === OTHER || networks.value === null ? typed.value : chosen.value))
const open = computed(() => networks.value?.find((n) => n.name === ssid.value)?.secured === false)

const log = ref<string[]>([])
const reason = computed(() => lastReason(log.value))
// One can also happen with the right password.
const refused = computed(() => refusals(log.value) >= 3)
const copied = ref(false)

const port = shallowRef<SerialPort>()
let client: ImprovSerial | undefined
let reader: ReadableStreamDefaultReader<Uint8Array> | undefined
let reading: Promise<void> | undefined
let stopListing: (() => Promise<void>) | undefined

onMounted(() => {
  state.value = 'serial' in navigator ? 'idle' : 'unsupported'
})
onBeforeUnmount(close)

function fail(text: string) {
  error.value = text
  state.value = 'error'
}

async function start() {
  let picked: SerialPort
  try {
    picked = await navigator.serial.requestPort()
  } catch {
    return // The list of ports was closed.
  }
  state.value = 'opening'
  log.value = []
  networks.value = undefined
  try {
    await picked.open({ baudRate: BAUD_RATE, bufferSize: 8192 })
  } catch {
    fail('The port is in use. Close other programs and tabs that use the board, such as a log window, and try again.')
    return
  }
  port.value = picked

  const improv = new ReadableStream<Uint8Array>({
    start(controller) {
      reading = read(picked, controller)
    },
  })
  try {
    const { ImprovSerial } = await import('@improv-wifi/serial-sdk/dist/serial')
    const quiet = () => {}
    client = new ImprovSerial({ readable: improv, writable: picked.writable } as SerialPort, {
      log: quiet,
      error: quiet,
      debug: quiet,
    })
    const info = await client.initialize(ANSWER_TIMEOUT)
    client.addEventListener('disconnect', onDisconnect)
    version.value = info.version
    if (info.firmware !== BRIDGE) {
      await close()
      fail(`This board runs ${info.firmware}, not the bridge. Pick another port, or install the bridge first.`)
      return
    }
  } catch {
    await close()
    fail(
      'The board doesn’t answer. Check that you picked the right port and that the bridge is installed on it. Then press RESET on the board and try again.',
    )
    return
  }
  if (client.state === State.STOPPED) {
    await close()
    fail('Wi-Fi is turned off on this board.')
    return
  }
  alreadyConnected.value = client.state === State.PROVISIONED
  showForm()
}

/** Hands everything from the board to Improv, and keeps the log of it. */
async function read(from: SerialPort, improv: ReadableStreamDefaultController<Uint8Array>) {
  const toLog = logReader(addLine)
  // After noise on the line the port has a new stream. After close() or without the board it has none.
  while (port.value === from && from.readable) {
    reader = from.readable.getReader()
    try {
      while (true) {
        const { value, done } = await reader.read()
        if (done) break
        toLog(value)
        improv.enqueue(value)
      }
    } catch {
      // The loop above sees if there is a new stream.
    } finally {
      reader.releaseLock()
    }
  }
  try {
    improv.close() // Improv reports it as a disconnect.
  } catch {
    // Improv has stopped already.
  }
}

function showForm() {
  state.value = 'form'
  stopListing = client!.subscribeSSIDs((found) => {
    networks.value = found
    if (!found) return
    // The strongest one is most likely the right one.
    if (!chosen.value) chosen.value = [...found].sort((a, b) => b.rssi - a.rssi)[0]?.name ?? OTHER
  })
}

async function connect() {
  state.value = 'connecting'
  copied.value = false
  log.value = []
  await stopListing?.()
  stopListing = undefined
  try {
    await client!.provision(ssid.value, open.value ? '' : password.value, CONNECT_TIMEOUT)
  } catch {
    if (state.value === 'connecting') state.value = 'failed'
    return
  }
  state.value = 'connected'
  password.value = ''
  await close()
}

function addLine(line: string) {
  const names = networks.value?.map((n) => n.name) ?? []
  log.value = [...log.value, cleanLine(line, [password.value, ssid.value, ...names])].slice(-LOG_LINES)
}

async function onDisconnect() {
  if (!port.value) return // close() did it.
  await close()
  fail('The board was disconnected. Plug it in again and try once more.')
}

/** Frees the port, so that the installer and other programs can use the board. */
async function close() {
  const closing = port.value
  if (!closing) return
  port.value = undefined
  stopListing?.()
  stopListing = undefined
  client = undefined
  await reader?.cancel().catch(() => {})
  await reading
  await closing.close().catch(() => {})
}

async function cancel() {
  await close()
  password.value = ''
  state.value = 'idle'
}

async function copyLog() {
  await navigator.clipboard.writeText(log.value.join('\n'))
  copied.value = true
}
</script>

<template>
  <div class="flash wifi" aria-live="polite">
    <template v-if="state === 'idle' || state === 'error'">
      <p v-if="state === 'error'"><strong>{{ error }}</strong></p>
      <button type="button" class="flash-button" @click="start">Connect to Wi-Fi</button>
      <p>For a board that has the bridge already. It keeps its devices.</p>
    </template>

    <p v-else-if="state === 'unsupported'">
      <strong>This browser can't reach USB devices.</strong> Open this page on a computer, in the newest
      Chrome, Edge or Firefox.
    </p>

    <p v-else-if="state === 'opening'">Talking to the board…</p>

    <form v-else-if="state === 'form'" @submit.prevent="connect">
      <p v-if="alreadyConnected">This bridge has a Wi-Fi network already. You can give it another one.</p>
      <p v-if="networks === undefined">Looking for networks…</p>
      <template v-else>
        <label v-if="networks">
          Network
          <select v-model="chosen">
            <option v-for="n in networks" :key="n.name" :value="n.name">{{ n.name }}</option>
            <option :value="OTHER">Another network…</option>
          </select>
        </label>
        <label v-if="networks === null || chosen === OTHER">
          Name of the network
          <input v-model="typed" required maxlength="32" autocomplete="off" autocapitalize="off" spellcheck="false" />
        </label>
        <template v-if="!open">
          <label>
            Password
            <input
              v-model="password"
              :type="showPassword ? 'text' : 'password'"
              maxlength="64"
              autocomplete="off"
              autocapitalize="off"
              spellcheck="false"
            />
          </label>
          <p v-if="password !== password.trim()">This password starts or ends with a space. Is that right?</p>
          <label class="check"><input v-model="showPassword" type="checkbox" /> Show the password</label>
        </template>
        <p>Is your network missing? Most boards see only 2.4 GHz networks.</p>
      </template>
      <div class="actions">
        <button v-if="networks !== undefined" type="submit" class="flash-button">Connect</button>
        <button type="button" class="flash-button quiet" @click="cancel">Cancel</button>
      </div>
    </form>

    <p v-else-if="state === 'connecting'">
      Connecting to <strong>{{ ssid }}</strong>… This can take a minute or two.
    </p>

    <template v-else-if="state === 'connected'">
      <p><strong>The bridge is on your Wi-Fi.</strong> You can go on with step 3.</p>
    </template>

    <template v-else-if="state === 'failed'">
      <p><strong>The bridge couldn't connect to {{ ssid }}.</strong></p>
      <p v-if="refused">
        The router is in reach, but it refused the bridge again and again. That is almost always a wrong password.
      </p>
      <p v-else-if="reason">The last reason in its log: {{ reason }}.</p>
      <ul>
        <li v-if="old && !refused">
          This board has version {{ version }}. Some small boards can't connect at full power, and since
          0.4.1 the bridge then tries again with less. Install the newest version with the button in step
          1, without erasing the board.
        </li>
        <li>
          Press <strong>Try again</strong> and compare the password with the one that works on another device, character
          by character. Also check that you picked the right network.
        </li>
        <li v-if="!refused">Use a 2.4 GHz network. Most boards can't use 5 GHz.</li>
        <li>If your router allows only WPA3, set it to WPA2, or to WPA2 and WPA3 together.</li>
        <li v-if="!refused">Hold the board closer to the router, or try a hotspot on your phone.</li>
      </ul>
      <p v-if="alreadyConnected">Your old network is still saved. Press <strong>RESET</strong> on the board to go back to it.</p>
      <div class="actions">
        <button type="button" class="flash-button" @click="showForm">Try again</button>
        <button type="button" class="flash-button quiet" @click="cancel">Close</button>
      </div>
      <details v-if="log.length">
        <summary>The board's log</summary>
        <p>
          If it still fails, copy this into
          <a href="https://github.com/shakogegia/espnow2mqtt/issues/new/choose">a new issue</a>. Names of
          networks and your password are hidden.
        </p>
        <pre tabindex="0">{{ log.join('\n') }}</pre>
        <button type="button" class="flash-button quiet" @click="copyLog">{{ copied ? 'Copied' : 'Copy the log' }}</button>
      </details>
    </template>
  </div>
</template>

<style scoped>
form,
label {
  display: grid;
  gap: 6px;
}
form {
  gap: 14px;
}
label {
  font-weight: 600;
}
.check {
  display: flex;
  align-items: center;
  gap: 8px;
  font-weight: 400;
}
select,
input:not([type='checkbox']) {
  width: 100%;
  max-width: 360px;
  height: 42px;
  padding: 0 12px;
  border: 1px solid var(--vp-c-border);
  border-radius: 6px;
  background: var(--vp-c-bg);
  color: var(--vp-c-text-1);
  font-size: 16px;
}
select {
  appearance: auto;
}
ul {
  margin: 12px 0;
}
strong {
  color: var(--vp-c-text-1);
}
p + .actions {
  margin-top: 14px;
}
form p + .actions {
  margin-top: 0;
}
.actions {
  display: flex;
  flex-wrap: wrap;
  gap: 12px;
}
details {
  margin-top: 16px;
}
summary {
  cursor: pointer;
}
pre {
  max-height: 260px;
  margin: 12px 0;
  padding: 12px;
  overflow: auto;
  border-radius: 6px;
  background: var(--vp-code-block-bg);
  font-size: 13px;
  line-height: 1.5;
}
</style>
