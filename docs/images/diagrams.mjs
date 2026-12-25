// Draws the moving pictures of the README and the docs, for light and dark pages, wide and narrow.
// Run it after a change: node docs/images/diagrams.mjs
import { readFileSync, writeFileSync } from 'node:fs'

const THEMES = {
  light: {
    top: '#eff6fd', ground: '#dce9f7', text: '#17324d', quiet: '#46617c', wire: '#9fc0e0',
    page: '#eef2f6', card: '#ffffff', ink: '#1c2833', soft: '#5d6b78', bar: '#ffffff', flash: 0.22,
    icons: { t: '#c44a2f', p: '#2f7d4f', d: '#a86a00' },
  },
  dark: {
    top: '#1d2e41', ground: '#131f2d', text: '#eaf2fa', quiet: '#a5b8ca', wire: '#3d5f82',
    page: '#10171f', card: '#1d2833', ink: '#eef4f9', soft: '#a3b1be', bar: '#18222c', flash: 0.4,
    icons: { t: '#ff9478', p: '#6fce93', d: '#f0b64a' },
  },
}
const CORAL = '#c44a2f'
const GREEN = '#2f7d4f'
const YELLOW = '#a86a00'

// The rendered objects. Each mark is a flat face in the picture, as parts of its size:
// where the face starts, and where one centimeter to the right and one down on it lead.
const MARKS = {
  bridge: { led: [0.5654, 0.3788, 0.1631, 0.0385, 0.0726, -0.0864] },
  thermo: { led: [0.4934, 0.6692, 0.1205, 0.0232, -0.0106, 0.1209], screen: [0.3222, 0.2611, 0.1205, 0.0232, -0.0106, 0.1209] },
  sensor: { led: [0.4074, 0.3254, 0.1093, 0.0211, -0.0096, 0.1097] },
  plant: { led: [0.5841, 0.4305, 0.1, 0.0193, -0.0051, 0.0967] },
  plug: { led: [0.5292, 0.2604, 0.1205, 0.0232, -0.0106, 0.1209] },
  tablet: { screen: [0.1749, 0.3213, 0.0545, -0.0056, 0.0022, 0.0521] },
}
const HOUSE = 'M120.001 0c-3.787 0-7.573 1.499-10.444 4.49L12.211 105.905a25.921 25.921 0 0 0-2.098 2.501 35.25 35.25 0 0 0-1.96 2.942c-3.01 5.021-5.285 11.318-6.074 16.898-.03.21-.088.429-.11.636a27.355 27.355 0 0 0-.213 3.317v93.023a14.78 14.78 90 0 0 14.78 14.78h90.92L67.422 198.29a20.2 20.2 90 1 1 12.542-13.06l31.17 32.474V98.726a20.2 20.2 90 1 1 17.734 0v83.44l31.001-32.299a20.2 20.2 90 1 1 12.267 13.357l-43.269 45.082V240h94.9a14.479 14.479 90 0 0 14.478-14.479v-93.314c0-1.059-.069-2.168-.214-3.314-.7-5.73-3.06-12.327-6.183-17.537a35.801 35.801 0 0 0-1.955-2.937 26.271 26.271 0 0 0-2.102-2.506L130.444 4.486C127.573 1.494 123.786-.002 120.001 0'

const round = (n) => Math.round(n * 100) / 100
const file = (name) => readFileSync(new URL(`parts/${name}.webp`, import.meta.url)).toString('base64')

// A rendered object, with its middle at x, y
const image = (name, x, y, size) =>
  `<image x="${round(x - size / 2)}" y="${round(y - size / 2)}" width="${size}" height="${size}" href="data:image/webp;base64,${file(name)}"/>`

// Everything inside lies on a face of the object. One unit is 1/scale centimeters.
const onFace = (name, mark, x, y, size, scale, inside) => {
  const [ox, oy, ...m] = MARKS[name][mark]
  const [a, b, c, d] = m.map((v) => (v * size) / scale).map((v) => v.toFixed(4))
  return `<g transform="matrix(${a} ${b} ${c} ${d} ${round(x + (ox - 0.5) * size)} ${round(y + (oy - 0.5) * size)})">${inside}</g>`
}

// Two states of a text, one for each half of the loop
const pair = (name, texts, attributes) =>
  texts.map((t, i) => `<text class="${name}-${'ab'[i]}" ${attributes}>${t}</text>`).join('')

const light = (id, color, r) =>
  `<circle r="${r}" fill="${color}" opacity=".25"/><g class="lit-${id}"><circle r="${r * 2.6}" fill="${color}" opacity=".28"/><circle r="${r}" fill="${color}"/></g>`

const DRAW = {
  thermo: (p, c, s) => image('thermo', p.x, p.y, p.size) +
    onFace('thermo', 'screen', p.x, p.y, p.size, 20,
      pair(`old-${s.id}`, s.values.map((v) => v.replace(' °C', '°')), 'x="34" y="32" font-size="25" font-weight="700" letter-spacing="-1" text-anchor="middle" fill="#1c2833"')) +
    onFace('thermo', 'led', p.x, p.y, p.size, 20, light(s.id, '#22b06a', 3)),
  plant: (p, c, s) => image('plant', p.x, p.y, p.size) + onFace('plant', 'led', p.x, p.y, p.size, 20, light(s.id, '#22b06a', 3)),
  door: (p, c, s) => image('sensor', p.x, p.y, p.size) + `<g class="door">${image('magnet', p.x, p.y, p.size)}</g>` +
    onFace('sensor', 'led', p.x, p.y, p.size, 20, light(s.id, '#22b06a', 3.4)),
  plug: (p) => image('plug', p.x, p.y, p.size) + onFace('plug', 'led', p.x, p.y, p.size, 20, light('relay', '#22b06a', 3)),
  bridge: (p) => image('bridge', p.x, p.y, p.size) + onFace('bridge', 'led', p.x, p.y, p.size, 100, light('bridge', '#1f8cff', 15)),
  tablet: (p, c, s) => image('tablet', p.x, p.y, p.size) + onFace('tablet', 'screen', p.x, p.y, p.size, 40, dashboard(c, s)),
}

const ICONS = {
  temperature: 'M15 13V5a3 3 0 0 0-6 0v8a5 5 0 1 0 6 0m-3-9a1 1 0 0 1 1 1v3h-2V5a1 1 0 0 1 1-1',
  moisture: 'M12 20a6 6 0 0 1-6-6c0-4 6-10.75 6-10.75S18 10 18 14a6 6 0 0 1-6 6',
  door: 'M8 3a2 2 0 0 0-2 2v16h12V5a2 2 0 0 0-2-2zm6 8h2v2h-2z',
}

// Home Assistant on the tablet, 452 by 300
function dashboard(c, sensors) {
  const card = (s, x, y, w, h) => `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="16" fill="${c.card}"/>
<rect class="got-${s.id}" x="${x}" y="${y}" width="${w}" height="${h}" rx="16" fill="${s.color}" opacity="0"/>
<circle cx="${x + 36}" cy="${y + 38}" r="22" fill="${s.color}" opacity=".18"/>
<path transform="translate(${x + 21} ${y + 23}) scale(1.25)" d="${ICONS[s.icon]}" fill="${s.shown}"/>`
  const [first, second, third] = sensors
  return `<clipPath id="screen"><rect width="452" height="300" rx="18"/></clipPath><g clip-path="url(#screen)">
<rect width="452" height="300" fill="${c.page}"/><rect width="452" height="60" fill="${c.bar}"/>
<path transform="translate(16 11) scale(.158)" d="${HOUSE}" fill="#18bcf2"/>
<text x="66" y="39" font-size="26" font-weight="700" fill="${c.ink}">Home Assistant</text>
${card(first, 14, 74, 206, 212)}
<path d="M14 246c24 0 28-14 52-14s30 13 54 9 26-22 50-22 24 7 50 3v48a16 16 0 0 1-16 16H30a16 16 0 0 1-16-16z" fill="${first.color}" opacity=".22"/>
<path d="M14 246c24 0 28-14 52-14s30 13 54 9 26-22 50-22 24 7 50 3" fill="none" stroke="${first.shown}" stroke-width="3.5"/>
<text x="82" y="120" font-size="23" fill="${c.soft}">${first.name}</text>
${pair(`new-${first.id}`, first.values, `x="30" y="188" font-size="46" font-weight="700" letter-spacing="-1.5" fill="${c.ink}"`)}
${[second, third].map((s, i) => `${card(s, 232, 74 + i * 109, 206, 103)}
<text x="300" y="${106 + i * 109}" font-size="23" fill="${c.soft}">${s.name}</text>
${pair(`new-${s.id}`, s.values, `x="300" y="${146 + i * 109}" font-size="34" font-weight="700" letter-spacing="-.5" fill="${c.ink}"`)}`).join('\n')}
</g>`
}

const SENSORS = [
  { id: 't', looks: 'thermo', color: CORAL, icon: 'temperature', name: 'Bedroom', values: ['22.6 °C', '22.4 °C'] },
  { id: 'p', looks: 'plant', color: GREEN, icon: 'moisture', name: 'Plant', values: ['38 %', '64 %'] },
  { id: 'd', looks: 'door', color: YELLOW, icon: 'door', name: 'Door', values: ['Open', 'Closed'] },
]

// Seconds: a new reading starts every STEP, and every device sends twice in the loop.
const STEP = 1.4
const FIRST = 0.55 // to the bridge or the relay
const PAUSE = 0.12
const SECOND = 0.45

const at = ([a, b, c, d], t) => [0, 1].map((i) =>
  (1 - t) ** 3 * a[i] + 3 * (1 - t) ** 2 * t * b[i] + 3 * (1 - t) * t * t * c[i] + t ** 3 * d[i])
const curve = (p) => `M${p[0]}C${p.slice(1).join(' ')}`
const ease = (t) => (t < 0.5 ? 2 * t * t : 1 - (2 - 2 * t) ** 2 / 2)

function draw({ title, width, height, size, sensors, hub, end, texts, bends }, c) {
  const list = sensors.map((s) => ({ ...s, shown: c.icons[s.id] }))
  const loop = STEP * sensors.length * 2
  const half = loop / 2
  const pc = (s, of) => `${round((s / of) * 100)}%`
  const rules = []
  const frames = []
  const animate = (selector, name, seconds, steps, delay = 0) => {
    rules.push(`${selector}{animation:${name} ${round(seconds)}s linear ${round(delay)}s infinite backwards}`)
    frames.push(`@keyframes ${name}{${steps.join('')}}`)
  }
  const wires = []
  const chips = []
  const last = [[hub.x, hub.y], ...bends.last, [end.x, end.y]]
  list.forEach((s, i) => {
    const p = [[s.x, s.y], ...bends[s.id], [hub.x, hub.y]]
    wires.push(p)
    const start = i * STEP + 0.25
    // The value travels: along the first line, a short stop out of sight, along the second line.
    const steps = []
    const put = (t, [x, y], o) => steps.push(`${pc(t, half)}{transform:translate(${round(x)}px,${round(y)}px);opacity:${o}}`)
    put(0, p[0], 0)
    put(start - 0.01, p[0], 0)
    for (let k = 0; k <= 8; k++) put(start + (FIRST * k) / 8, at(p, ease(k / 8)), 1)
    for (let k = 0; k <= 8; k++) put(start + FIRST + PAUSE + (SECOND * k) / 8, at(last, ease(k / 8)), 1)
    put(start + FIRST + PAUSE + SECOND + 0.01, last[3], 0)
    put(half, last[3], 0)
    animate(`.go-${s.id}`, `go-${s.id}`, half, steps)
    const texts = s.values.map((v) => v.replace(' °C', '°'))
    const w = Math.max(...texts.map((t) => t.length)) * 7.4 + 20
    chips.push(`<g class="go-${s.id}" opacity="0"><rect x="${-w / 2}" y="-13" width="${w}" height="26" rx="13" fill="${s.color}"/>${
      pair(`old-${s.id}`, texts, 'y="5" font-size="14" font-weight="700" text-anchor="middle" fill="#fff"')}</g>`)

    // Its light, the change of its value, and the change in Home Assistant
    animate(`.lit-${s.id}`, `lit-${s.id}`, half, [`0%,${pc(start - 0.25, half)}{opacity:0}`, `${pc(start - 0.15, half)},${pc(start + 0.2, half)}{opacity:1}`, `${pc(start + 0.5, half)},100%{opacity:0}`])
    const change = (name, t) => {
      const [x, y] = [pc(t, loop), pc(t + half, loop)]
      const [x2, y2] = [pc(t + 0.02, loop), pc(t + half + 0.02, loop)]
      animate(`.${name}-a`, `${name}-a`, loop, [`0%,${x}{opacity:0}`, `${x2},${y}{opacity:1}`, `${y2},100%{opacity:0}`])
      animate(`.${name}-b`, `${name}-b`, loop, [`0%,${x}{opacity:1}`, `${x2},${y}{opacity:0}`, `${y2},100%{opacity:1}`])
    }
    change(`old-${s.id}`, start - 0.2)
    if (end.looks === 'tablet') {
      const there = start + FIRST + PAUSE + SECOND
      change(`new-${s.id}`, there)
      animate(`.got-${s.id}`, `got-${s.id}`, half, [`0%,${pc(there, half)}{opacity:0}`, `${pc(there + 0.08, half)}{opacity:${c.flash}}`, `${pc(there + 0.9, half)},100%{opacity:0}`])
    }
    if (s.looks === 'door') {
      const move = size.door
      animate('.door', 'door', loop, [`0%,${pc(start - 0.45, loop)}{transform:none}`, `${pc(start - 0.2, loop)},${pc(start + half - 0.45, loop)}{transform:translate(${move}px,${round(move * 0.19)}px)}`, `${pc(start + half - 0.2, loop)},100%{transform:none}`])
    }
  })
  // The light in the middle blinks at every reading, and the one at the end of a relay too.
  const blink = (id, t) => animate(`.lit-${id}`, `lit-${id}`, STEP, [`0%{opacity:0}`, `${pc(0.1, STEP)},${pc(0.3, STEP)}{opacity:1}`, `${pc(0.7, STEP)},100%{opacity:0}`], t - STEP)
  blink(hub.looks === 'plug' ? 'relay' : 'bridge', 0.25 + FIRST - 0.1)
  if (end.looks === 'bridge') blink('bridge', 0.25 + FIRST + PAUSE + SECOND - 0.1)

  return `<svg xmlns="http://www.w3.org/2000/svg" width="${size.shown}" height="${Math.round((size.shown * height) / width)}" viewBox="0 0 ${width} ${height}" role="img">
<title>${title}</title>
<style>
text{font-family:Inter,-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif}
.name{font-size:17px;font-weight:700;fill:${c.text};text-anchor:middle}
.note{font-size:13.5px;fill:${c.quiet};text-anchor:middle}
.kind{font-size:13px;font-weight:600;fill:${c.quiet};text-anchor:middle}
${list.map((s) => `.old-${s.id}-a,.new-${s.id}-a`).join()}{opacity:0}
@media (prefers-reduced-motion:no-preference){
${rules.join('\n')}
}
${frames.join('\n')}
</style>
<defs><linearGradient id="ground" x2="0" y2="1"><stop stop-color="${c.top}"/><stop offset="1" stop-color="${c.ground}"/></linearGradient></defs>
<rect width="${width}" height="${height}" rx="18" fill="url(#ground)"/>
<g fill="none" stroke="${c.wire}" stroke-width="2.5" stroke-linecap="round">
<g stroke-dasharray=".1 7">${wires.map((p) => `<path d="${curve(p)}"/>`).join('')}${end.looks === 'bridge' ? `<path d="${curve(last)}"/>` : ''}</g>
${end.looks === 'bridge' ? '' : `<path d="${curve(last)}"/>`}</g>
${chips.join('\n')}
${list.map((s) => DRAW[s.looks](s, c, s)).join('\n')}
${DRAW[hub.looks](hub, c)}
${DRAW[end.looks](end, c, list)}
${texts.map(([kind, x, y, text]) => `<text class="${kind}" x="${x}" y="${y}">${text}</text>`).join('\n')}
</svg>
`
}

const place = (...spots) => spots.map(([x, y, size], i) => ({ ...SENSORS[i], x, y, size }))
const OVERVIEW = 'Three devices send readings to the bridge over ESP-NOW. The bridge passes them on to Home Assistant over MQTT.'
const RELAY = 'A far device reaches the bridge over ESP-NOW, through a relay between them.'

const PICTURES = {
  overview: {
    title: OVERVIEW, width: 780, height: 372, size: { shown: 1000, door: 17 },
    sensors: place([82, 90, 158], [194, 176, 200], [74, 240, 166]),
    hub: { looks: 'bridge', x: 378, y: 172, size: 216 },
    end: { looks: 'tablet', x: 650, y: 164, size: 350 },
    bends: { t: [[190, 40], [300, 60]], p: [[260, 176], [310, 172]], d: [[180, 330], [300, 300]], last: [[440, 172], [530, 168]] },
    texts: [
      ['kind', 340, 62, 'ESP-NOW'], ['kind', 495, 156, 'MQTT'],
      ['name', 134, 334, 'Devices'], ['note', 134, 354, 'sleep between readings'],
      ['name', 384, 334, 'Bridge'], ['note', 384, 354, 'an ESP32, always on'],
      ['name', 650, 334, 'Home Assistant'], ['note', 650, 354, 'with your MQTT broker'],
    ],
  },
  'overview-narrow': {
    title: OVERVIEW, width: 360, height: 622, size: { shown: 360, door: 11 },
    sensors: place([62, 108, 146], [182, 104, 172], [290, 110, 150]),
    hub: { looks: 'bridge', x: 180, y: 276, size: 206 },
    end: { looks: 'tablet', x: 180, y: 480, size: 446 },
    bends: { t: [[62, 190], [100, 240]], p: [[182, 170], [180, 210]], d: [[292, 190], [260, 240]], last: [[180, 330], [180, 390]] },
    texts: [
      ['name', 180, 28, 'Devices'], ['kind', 46, 214, 'ESP-NOW'],
      ['name', 60, 282, 'Bridge'], ['note', 60, 301, 'an ESP32'], ['kind', 238, 352, 'MQTT'],
      ['name', 180, 606, 'Home Assistant'],
    ],
  },
  relay: {
    title: RELAY, width: 780, height: 290, size: { shown: 1000, door: 17 },
    sensors: place([134, 120, 176]),
    hub: { looks: 'plug', x: 390, y: 120, size: 176 },
    end: { looks: 'bridge', x: 646, y: 118, size: 220 },
    bends: { t: [[210, 86], [310, 86]], last: [[470, 86], [570, 86]] },
    texts: [
      ['kind', 262, 74, 'ESP-NOW'], ['kind', 518, 74, 'ESP-NOW'],
      ['name', 134, 250, 'Far device'], ['note', 134, 270, 'too far for the bridge'],
      ['name', 390, 250, 'Relay'], ['note', 390, 270, 'a device on mains power'],
      ['name', 646, 250, 'Bridge'], ['note', 646, 270, 'an ESP32, always on'],
    ],
  },
}

for (const [name, picture] of Object.entries(PICTURES)) {
  for (const [theme, colors] of Object.entries(THEMES)) {
    writeFileSync(new URL(`${name}-${theme}.svg`, import.meta.url), draw(picture, colors))
  }
}
