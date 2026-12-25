// Draws the diagrams of the README and the docs, each for a light and a dark page.
// They look like the animation on the first page of the site (PacketFlow.vue).
// Run it after a change: node docs/images/diagrams.mjs
import { writeFileSync } from 'node:fs'

const THEMES = {
  light: {
    tile: '#fff', line: '#c2c2c4', air: '#929295', text: '#3c3c43', quiet: '#67676c',
    accent: '#0b5cad', soft: '#e7eff7', pill: '#0b5cad', led: '#18a058',
  },
  dark: {
    tile: '#1b1f26', line: '#4a4d55', air: '#7d8590', text: '#dfdfd6', quiet: '#a0a5ad',
    accent: '#7ab8f5', soft: '#263a50', pill: '#2f74b8', led: '#3fb950',
  },
}

const TILE = 72
const TOP = 14
const MIDDLE = TOP + TILE / 2

const CHIP = `<path d="M12 11V7h5v4h5V7h5v4M4 16h4m-4 5h4m-4 5h4m24-10h4m-4 5h4m-4 5h4"/>
<rect x="8" y="11" width="24" height="20" rx="3"/><rect x="13" y="16" width="9" height="9" rx="1.5"/>`
const ICONS = {
  device: `<g class="sleeper">${CHIP}</g><circle class="led blink" cx="27" cy="26" r="1.8"/>`,
  relay: `${CHIP}<circle class="led" cx="27" cy="26" r="1.8"/>`,
  bridge: `<path d="M28 21V10M24.5 13.5a5 5 0 0 1 0-7m7 0a5 5 0 0 1 0 7M21.6 16a9 9 0 0 1 0-12m12.8 0a9 9 0 0 1 0 12M22 27h8"/>
<rect x="5" y="21" width="30" height="12" rx="3"/><circle class="led" cx="11" cy="27" r="1.8"/>`,
  broker: `<rect x="6" y="7" width="28" height="11" rx="3"/><rect x="6" y="22" width="28" height="11" rx="3"/>
<path d="M20 12.5h8M20 27.5h8"/><circle class="led" cx="12" cy="12.5" r="1.8"/><circle class="led" cx="12" cy="27.5" r="1.8"/>`,
}

function node({ icon, name, notes = [], x, width = TILE }) {
  const left = x - width / 2
  const content = icon
    ? `<svg class="icon" x="${x - 23}" y="${MIDDLE - 23}" width="46" height="46" viewBox="0 0 40 40">${ICONS[icon]}</svg>`
    : `<rect class="row" x="${left + 5}" y="${TOP + 6}" width="${width - 10}" height="29" rx="8"/>
<svg class="icon small" x="${left + 11}" y="${TOP + 12}" width="17" height="17" viewBox="0 0 16 16"><path d="M6 9.3V3.5a2 2 0 0 1 4 0v5.8a3.2 3.2 0 1 1-4 0zM8 6v5"/></svg>
<text class="value" x="${left + width - 12}" y="${TOP + 26}">22.6 °C</text>
<svg class="icon small" x="${left + 11}" y="${TOP + 43}" width="17" height="17" viewBox="0 0 16 16"><circle cx="8" cy="8" r="5.8"/><path d="M8 4.8V8l2.2 1.5"/></svg>
<text class="value" x="${left + width - 12}" y="${TOP + 57}">5 min</text>`
  const zzz = icon === 'device' ? `<text class="zzz" x="${left + width - 24}" y="${TOP + 19}">z<tspan dy="-4" font-size="16">z</tspan></text>` : ''
  return `<rect class="tile" x="${left}" y="${TOP}" width="${width}" height="${TILE}" rx="16"/>
${content}${zzz}
<text class="name" x="${x}" y="${TOP + TILE + 24}">${name}</text>
${notes.map((note, i) => `<text class="note" x="${x}" y="${TOP + TILE + 44 + i * 18}">${note}</text>`).join('\n')}`
}

function link(from, to, kind) {
  const start = from.x + (from.width ?? TILE) / 2 + 5
  const end = to.x - (to.width ?? TILE) / 2 - 5
  return `<path class="line${kind === 'ESP-NOW' ? ' air' : ''}" d="M${start + 4} ${MIDDLE}H${end - 4}"/>
<path class="head" d="M${start + 5} ${MIDDLE - 4}l-5 4 5 4M${end - 5} ${MIDDLE - 4}l5 4-5 4"/>
<text class="note" x="${(start + end) / 2}" y="${MIDDLE - 13}">${kind}</text>`
}

// A packet starts behind the middle of one tile and ends behind the middle of another.
// The times are percents of the loop.
function packet({ id, from, to, start, end, text }) {
  const shape = text
    ? `<rect class="pill" x="-22" y="-11" width="44" height="22" rx="11"/><text class="on-pill" y="4.5">${text}</text>`
    : '<circle class="pill" r="5"/>'
  return {
    svg: `<g transform="translate(0 ${MIDDLE})"><g class="packet" style="animation-name:${id}">${shape}</g></g>`,
    css: `@keyframes ${id}{0%,${start}%{transform:translateX(${from.x}px);opacity:1}${end}%{transform:translateX(${to.x}px);opacity:1}${end + 0.1}%,100%{transform:translateX(${to.x}px);opacity:0}}`,
  }
}

function draw({ width, height, title, nodes, links, packets, awake, arrives }, theme) {
  const drawn = packets.map(packet)
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}" viewBox="0 0 ${width} ${height}" role="img">
<title>${title}</title>
<style>
text{font-family:Inter,-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif;font-size:14px;text-anchor:middle;fill:${theme.quiet}}
.name{font-size:16px;font-weight:600;fill:${theme.text}}
.value{font-weight:600;text-anchor:end;fill:${theme.text}}
.zzz{font-size:13px;font-weight:600;text-anchor:start}
.tile{fill:${theme.tile};stroke:${theme.line}}
.icon{fill:none;stroke:${theme.text};stroke-width:1.6;stroke-linecap:round;stroke-linejoin:round}
.small{stroke:${theme.accent};stroke-width:1.4}
.led{fill:${theme.led};stroke:none}
.row{fill:${theme.soft};opacity:0}
.line,.head{fill:none;stroke:${theme.line};stroke-width:1.5;stroke-linecap:round;stroke-linejoin:round}
.line.air{stroke:${theme.air};stroke-width:2;stroke-dasharray:0 5}
.head{stroke:${theme.air}}
.pill{fill:${theme.pill}}
.on-pill{font-size:12px;font-weight:600;fill:#fff}
.sleeper{opacity:.45}
.blink,.packet{opacity:0}
@media (prefers-reduced-motion:no-preference){
.packet{animation:9s cubic-bezier(.4,.2,.6,.8) infinite}
.sleeper{animation:sleeper 9s infinite}
.blink{animation:awake 9s infinite}
.zzz{animation:asleep 9s infinite}
.row{animation:row 9s infinite}
}
@keyframes sleeper{0%,${awake[0]}%{opacity:.45}${awake[0] + 3}%,${awake[1]}%{opacity:1}${awake[1] + 4}%,100%{opacity:.45}}
@keyframes awake{0%,${awake[0]}%{opacity:0}${awake[0] + 3}%,${awake[1]}%{opacity:1}${awake[1] + 4}%,100%{opacity:0}}
@keyframes asleep{0%,${awake[0]}%{opacity:1}${awake[0] + 3}%,${awake[1]}%{opacity:0}${awake[1] + 4}%,100%{opacity:1}}
@keyframes row{0%,${arrives}%{opacity:0}${arrives + 3}%,${arrives + 18}%{opacity:1}${arrives + 26}%,100%{opacity:0}}
${drawn.map((p) => p.css).join('\n')}
</style>
${links.map(([from, to, kind]) => link(from, to, kind)).join('\n')}
${drawn.map((p) => p.svg).join('\n')}
${nodes.map(node).join('\n')}
</svg>
`
}

function overview() {
  const device = { icon: 'device', name: 'Device', notes: ['sleeps between', 'reports'], x: 56 }
  const bridge = { icon: 'bridge', name: 'Bridge', notes: ['an ESP32,', 'always on'], x: 220 }
  const broker = { icon: 'broker', name: 'Mosquitto', notes: ['your MQTT', 'broker'], x: 384 }
  const home = { name: 'Home Assistant', x: 564, width: 112 }
  return {
    width: 628,
    height: 154,
    title: 'Devices talk to the bridge over ESP-NOW. The bridge and Home Assistant talk over MQTT, through the Mosquitto broker.',
    nodes: [device, bridge, broker, home],
    links: [[device, bridge, 'ESP-NOW'], [bridge, broker, 'MQTT'], [broker, home, 'MQTT']],
    awake: [12, 46],
    arrives: 46,
    packets: [
      { id: 'report', from: device, to: bridge, start: 16, end: 29, text: '22.6°' },
      { id: 'answer', from: bridge, to: device, start: 31, end: 43 },
      { id: 'publish', from: bridge, to: broker, start: 29, end: 39, text: '22.6°' },
      { id: 'deliver', from: broker, to: home, start: 39, end: 49, text: '22.6°' },
    ],
  }
}

function relay() {
  const device = { icon: 'device', name: 'Far device', notes: ['out of the', 'bridge’s range'], x: 64 }
  const middle = { icon: 'relay', name: 'Relay', notes: ['any device on', 'mains power'], x: 244 }
  const bridge = { icon: 'bridge', name: 'Bridge', notes: ['answers through', 'the same relay'], x: 424 }
  return {
    width: 488,
    height: 154,
    title: 'A far device and the bridge talk over ESP-NOW through a relay between them.',
    nodes: [device, middle, bridge],
    links: [[device, middle, 'ESP-NOW'], [middle, bridge, 'ESP-NOW']],
    awake: [12, 72],
    arrives: 50,
    packets: [
      { id: 'report', from: device, to: middle, start: 16, end: 28, text: '22.6°' },
      { id: 'relayed', from: middle, to: bridge, start: 28, end: 40, text: '22.6°' },
      { id: 'answer', from: bridge, to: middle, start: 44, end: 56 },
      { id: 'answered', from: middle, to: device, start: 56, end: 68 },
    ],
  }
}

for (const [name, diagram] of Object.entries({ overview: overview(), relay: relay() })) {
  for (const [theme, colors] of Object.entries(THEMES)) {
    writeFileSync(new URL(`${name}-${theme}.svg`, import.meta.url), draw(diagram, colors))
  }
}
