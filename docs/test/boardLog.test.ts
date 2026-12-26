// The log that people copy into a public issue, with lines as ESPHome prints them.

import assert from 'node:assert/strict'
import { test } from 'node:test'
import { cleanLine, lastReason, logReader, refusals } from '../.vitepress/theme/boardLog.ts'

const REFUSED = "[W][wifi_esp32:1190]: Disconnected ssid='Home' bssid=\x1b[5mAA:BB:CC:DD:EE:FF\x1b[6m reason='4-Way Handshake Timeout'"

function read(...chunks: (string | Uint8Array)[]): string[] {
  const lines: string[] = []
  const take = logReader((line) => lines.push(line))
  for (const chunk of chunks) take(typeof chunk === 'string' ? new TextEncoder().encode(chunk) : chunk)
  return lines
}

test('hides names of networks, addresses and passwords', () => {
  const cases = {
    [REFUSED]: "[W][wifi_esp32:1190]: Disconnected ssid='[hidden]' bssid=[hidden] reason='4-Way Handshake Timeout'",
    "\x1b[0;32m[I][wifi:1713]: - 'The neighbors' \x1b[5m(AA:BB:CC:DD:EE:FF) \x1b[6m▂▄▆█ Ch: 6 -50dB P:0\x1b[0m":
      "[I][wifi:1713]: - '[hidden]' [hidden]▂▄▆█ Ch: 6 -50dB P:0",
    "[I][wifi:1713]: - 'The neighbors' (HIDDEN) \x1b[5m(AA:BB:CC:DD:EE:FF) \x1b[6m▂▄▆█":
      "[I][wifi:1713]: - '[hidden]' (HIDDEN) [hidden]▂▄▆█",
    '[D][wifi:754]: Loaded settings: Home': '[D][wifi:754]: Loaded settings: [hidden]',
    '[I][wifi:2927]: Roaming to AA:BB:CC:DD:EE:FF (+12 dB)': '[I][wifi:2927]: Roaming to [hidden] (+12 dB)',
    "[C][wifi:1516]:   SSID: \x1b[5m'Home'\x1b[6m": '[C][wifi:1516]:   SSID: [hidden]',
    // A line that breaks off
    '[C][wifi:1516]:   SSID: \x1b[5m\'Ho': '[C][wifi:1516]:   SSID: [hidden]',
  }
  for (const [line, clean] of Object.entries(cases)) assert.equal(cleanLine(line, []), clean)
})

test('hides what the person typed, wherever it is', () => {
  assert.equal(cleanLine('Trying pa$$word (1) for Home', ['pa$$word (1)', 'Home']), 'Trying [hidden] for [hidden]')
  // An open network has no password, and a short name is a part of many words
  assert.equal(cleanLine('Connecting to it', ['', 'it']), 'Connecting to it')
})

test('finds out why the bridge has no connection', () => {
  const lost = "Disconnected ssid='[hidden]' reason='Probe Request Unsuccessful'"
  assert.equal(lastReason([REFUSED, lost, 'Retrying']), 'Probe Request Unsuccessful')
  assert.equal(lastReason(['Retrying']), undefined)
  assert.equal(refusals([REFUSED, lost, REFUSED, "reason='Authentication Failed'", "reason='Handshake Failed'"]), 4)
})

test('puts lines together and leaves out what is not a log', () => {
  assert.deepEqual(read('[I] on', 'e\r\n[I] two\n\n[I] not yet'), ['[I] one\r', '[I] two'])
  // The two halves of a character
  assert.deepEqual(read(new Uint8Array([0xe2, 0x96]), new Uint8Array([0x88, 0x0a])), ['█'])
  // Improv sends its answers in between, and the chip starts with another speed
  assert.deepEqual(read('IMPROV\x01\x01\x01\x04\xe5\n[I] one\n', new Uint8Array([0x80, 0xff, 0x0a])), ['[I] one'])
})
