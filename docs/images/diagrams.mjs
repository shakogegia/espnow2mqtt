// Draws the moving pictures of the README and the docs, for light and dark pages, wide and narrow.
// Run it after a change: node docs/images/diagrams.mjs
import { readFileSync, writeFileSync } from 'node:fs'

const THEMES = {
  light: {
    top: '#eff6fd', ground: '#dce9f7', text: '#17324d', quiet: '#46617c', wire: '#7fa9d1', pill: '#ffffff',
    page: '#eef2f6', card: '#ffffff', ink: '#1c2833', soft: '#5d6b78', bar: '#ffffff', flash: 0.22,
    icons: { t: '#c44a2f', p: '#2f7d4f', d: '#a86a00', l: '#6d4fa8' },
  },
  dark: {
    top: '#1d2e41', ground: '#131f2d', text: '#eaf2fa', quiet: '#a5b8ca', wire: '#4f789f', pill: '#2a4159',
    page: '#10171f', card: '#1d2833', ink: '#eef4f9', soft: '#a3b1be', bar: '#18222c', flash: 0.4,
    icons: { t: '#ff9478', p: '#6fce93', d: '#f0b64a', l: '#bda4f2' },
  },
}
const CORAL = '#c44a2f'
const GREEN = '#2f7d4f'
const YELLOW = '#a86a00'
const PURPLE = '#6d4fa8'
const BLUE = '#0b6fa8'

// The rendered objects. Each mark is a flat face in the picture, as parts of its size:
// where the face starts, and where one centimeter to the right and one down on it lead.
const MARKS = {
  bridge: { led: [0.5654, 0.3788, 0.1631, 0.0385, 0.0726, -0.0864] },
  thermo: { led: [0.4934, 0.6692, 0.1205, 0.0232, -0.0106, 0.1209], screen: [0.3222, 0.2611, 0.1205, 0.0232, -0.0106, 0.1209] },
  sensor: { led: [0.4074, 0.3254, 0.1093, 0.0211, -0.0096, 0.1097] },
  plant: { led: [0.5841, 0.4305, 0.1, 0.0193, -0.0051, 0.0967] },
  plug: { led: [0.5292, 0.2604, 0.1205, 0.0232, -0.0106, 0.1209] },
  tablet: { screen: [0.2974, 0.2592, 0.0481, 0.0113, -0.0189, 0.0435] },
  lampoff: { led: [0.4415, 0.762, 0.1236, 0.0238, -0.045, 0.0655] },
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
  // Home Assistant turns it on and off
  lamp: (p, c, s) => `<g class="on-b" opacity="0"><circle cx="${p.x}" cy="${p.y - p.size * 0.1}" r="${p.size * 0.52}" fill="url(#warm)"/></g>` +
    `<g>${image('lampoff', p.x, p.y, p.size)}</g><g class="on-b" opacity="0">${image('lampon', p.x, p.y, p.size)}</g>` +
    onFace('lampoff', 'led', p.x, p.y, p.size, 20, light(s.id, '#22b06a', 3)),
  plug: (p) => image('plug', p.x, p.y, p.size) + onFace('plug', 'led', p.x, p.y, p.size, 20, light('relay', '#22b06a', 3)),
  bridge: (p) => image('bridge', p.x, p.y, p.size) + onFace('bridge', 'led', p.x, p.y, p.size, 100, light('bridge', '#1f8cff', 15)),
  tablet: (p, c, s) => image('tablet', p.x, p.y, p.size) + onFace('tablet', 'screen', p.x, p.y, p.size, 40, dashboard(c, s)),
}

const ICONS = {
  temperature: 'M15 13V5a3 3 0 0 0-6 0v8a5 5 0 1 0 6 0m-3-9a1 1 0 0 1 1 1v3h-2V5a1 1 0 0 1 1-1',
  moisture: 'M12 20a6 6 0 0 1-6-6c0-4 6-10.75 6-10.75S18 10 18 14a6 6 0 0 1-6 6',
  lamp: 'M8 3h8l3.5 9h-15zM11 13.5h2V18h3v2.5H8V18h3z',
  door: 'M8 3a2 2 0 0 0-2 2v16h12V5a2 2 0 0 0-2-2zm6 8h2v2h-2z',
}

// Home Assistant on the tablet, 452 by 300
function dashboard(c, devices) {
  const cards = devices.map((s, i) => {
    const [x, y] = [12 + (i % 2) * 217, 70 + Math.floor(i / 2) * 112]
    const lamp = s.looks === 'lamp'
    return `<rect x="${x}" y="${y}" width="211" height="106" rx="16" fill="${c.card}"/>
<rect class="got-${s.id}" x="${x}" y="${y}" width="211" height="106" rx="16" fill="${s.color}" opacity="0"/>
<circle cx="${x + 34}" cy="${y + 34}" r="22" fill="${s.shown}" opacity=".18"/>
<path transform="translate(${x + 19} ${y + 19}) scale(1.25)" d="${ICONS[s.icon]}" fill="${s.shown}"/>
<text x="${x + 66}" y="${y + 43}" font-size="26" fill="${c.soft}">${s.name}</text>
${pair(`new-${s.id}`, s.values, `x="${x + 16}" y="${y + 91}" font-size="36" font-weight="700" letter-spacing="-.5" fill="${c.ink}"`)}
${lamp ? `<rect x="${x + 128}" y="${y + 60}" width="66" height="36" rx="18" fill="${c.soft}" opacity=".45"/><g class="new-l-a"><rect x="${x + 128}" y="${y + 60}" width="66" height="36" rx="18" fill="${BLUE}"/></g>
<g class="knob"><circle cx="${x + 146}" cy="${y + 78}" r="13" fill="#fff"/></g><circle class="tap" cx="${x + 161}" cy="${y + 78}" r="34" fill="${c.ink}" opacity="0"/>` : ''}`
  })
  return `<clipPath id="screen"><rect width="452" height="300" rx="18"/></clipPath><g clip-path="url(#screen)">
<rect width="452" height="300" fill="${c.page}"/><rect width="452" height="60" fill="${c.bar}"/>
<path transform="translate(14 10) scale(.165)" d="${HOUSE}" fill="#18bcf2"/>
<text x="66" y="40" font-size="28" font-weight="700" fill="${c.ink}">Home Assistant</text>
${cards.join('\n')}
</g>`
}

const SENSORS = [
  { id: 't', looks: 'thermo', color: CORAL, icon: 'temperature', name: 'Bedroom', values: ['22.6 °C', '22.4 °C'] },
  { id: 'p', looks: 'plant', color: GREEN, icon: 'moisture', name: 'Plant', values: ['38 %', '64 %'] },
  { id: 'd', looks: 'door', color: YELLOW, icon: 'door', name: 'Door', values: ['Open', 'Closed'] },
  { id: 'l', looks: 'lamp', color: PURPLE, icon: 'lamp', name: 'Lamp', values: ['On', 'Off'] },
]

// Seconds: something new starts every STEP, and every device has two turns in the loop.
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
  // The lamp comes between the others, so that both ways are seen early.
  const turns = { t: 0, l: 1, p: 2, d: 3 }
  const loop = STEP * sensors.length * 2
  const half = loop / 2
  const pc = (s, of) => `${round((s / of) * 100)}%`
  const rules = []
  const frames = []
  const animate = (selector, name, seconds, steps, delay = 0) => {
    rules.push(`${selector}{animation:${name} ${round(seconds)}s linear ${round(delay)}s infinite backwards}`)
    frames.push(`@keyframes ${name}{${steps.join('')}}`)
  }
  const change = (name, t) => {
    const [x, y] = [pc(t, loop), pc(t + half, loop)]
    const [x2, y2] = [pc(t + 0.02, loop), pc(t + half + 0.02, loop)]
    animate(`.${name}-a`, `${name}-a`, loop, [`0%,${x}{opacity:0}`, `${x2},${y}{opacity:1}`, `${y2},100%{opacity:0}`])
    animate(`.${name}-b`, `${name}-b`, loop, [`0%,${x}{opacity:1}`, `${x2},${y}{opacity:0}`, `${y2},100%{opacity:1}`])
  }
  const wires = []
  const blinks = []
  const chips = []
  const last = [[hub.x, hub.y], ...bends.last, [end.x, end.y]]
  // The other way: a tap in Home Assistant, and the lamp follows.
  const command = (s, p, start) => {
    const steps = []
    const put = (t, [x, y], o) => steps.push(`${pc(t, half)}{transform:translate(${round(x)}px,${round(y)}px);opacity:${o}}`)
    put(0, last[3], 0)
    put(start - 0.01, last[3], 0)
    for (let k = 0; k <= 8; k++) put(start + (SECOND * k) / 8, at(last, 1 - ease(k / 8)), 1)
    for (let k = 0; k <= 8; k++) put(start + SECOND + PAUSE + (FIRST * k) / 8, at(p, 1 - ease(k / 8)), 1)
    const there = start + SECOND + PAUSE + FIRST
    put(there + 0.01, p[0], 0)
    put(half, p[0], 0)
    animate('.go-l', 'go-l', half, steps)
    chips.push(`<g class="go-l" opacity="0"><rect x="-22" y="-14" width="44" height="28" rx="14" fill="${BLUE}"/>${
      pair('old-l', s.values, 'y="5.5" font-size="15" font-weight="700" text-anchor="middle" fill="#fff"')}</g>`)
    change('old-l', start - 0.2)
    change('new-l', start - 0.2)
    const [on, off] = [there, there + half]
    animate('.on-b', 'on', loop, [`0%,${pc(on - 0.05, loop)}{opacity:0}`, `${pc(on + 0.1, loop)},${pc(off - 0.05, loop)}{opacity:1}`, `${pc(off + 0.1, loop)},100%{opacity:0}`])
    animate('.knob', 'knob', loop, [`0%,${pc(start - 0.25, loop)}{transform:none}`, `${pc(start - 0.1, loop)},${pc(start + half - 0.25, loop)}{transform:translateX(30px)}`, `${pc(start + half - 0.1, loop)},100%{transform:none}`])
    animate('.tap', 'tap', half, [`0%,${pc(Math.max(start - 0.5, 0.01), half)}{opacity:0}`, `${pc(start - 0.3, half)}{opacity:.28}`, `${pc(start + 0.1, half)},100%{opacity:0}`])
    animate('.lit-l', 'lit-l', half, [`0%,${pc(there - 0.05, half)}{opacity:0}`, `${pc(there + 0.05, half)},${pc(there + 0.35, half)}{opacity:1}`, `${pc(there + 0.6, half)},100%{opacity:0}`])
    blinks.push(start + SECOND - 0.1)
  }
  list.forEach((s) => {
    const p = [[s.x, s.y], ...bends[s.id], [hub.x, hub.y]]
    wires.push(p)
    const start = turns[s.id] * STEP + 0.25
    // The value travels: along the first line, a short stop out of sight, along the second line.
    if (s.looks === 'lamp') return command(s, p, start)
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
    const w = Math.max(...texts.map((t) => t.length)) * 8 + 20
    chips.push(`<g class="go-${s.id}" opacity="0"><rect x="${-w / 2}" y="-13" width="${w}" height="26" rx="13" fill="${s.color}"/>${
      pair(`old-${s.id}`, texts, 'y="5" font-size="15" font-weight="700" text-anchor="middle" fill="#fff"')}</g>`)

    blinks.push(start + FIRST - 0.1)

    // Its light, the change of its value, and the change in Home Assistant
    animate(`.lit-${s.id}`, `lit-${s.id}`, half, [`0%,${pc(start - 0.25, half)}{opacity:0}`, `${pc(start - 0.15, half)},${pc(start + 0.2, half)}{opacity:1}`, `${pc(start + 0.5, half)},100%{opacity:0}`])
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
  // The light of the hub, and of the bridge behind a relay, at everything that passes
  const blink = (id, times) => animate(`.lit-${id}`, `lit-${id}`, half, [
    '0%{opacity:0}',
    ...times.sort((a, b) => a - b).map((t) => `${pc(t, half)}{opacity:0}${pc(t + 0.1, half)},${pc(t + 0.3, half)}{opacity:1}${pc(t + 0.6, half)}{opacity:0}`),
    '100%{opacity:0}',
  ])
  blink(hub.looks === 'plug' ? 'relay' : 'bridge', blinks)
  if (end.looks === 'bridge') blink('bridge', blinks.map((t) => t + PAUSE + SECOND))

  return `<svg xmlns="http://www.w3.org/2000/svg" width="${size.shown}" height="${Math.round((size.shown * height) / width)}" viewBox="0 0 ${width} ${height}" role="img">
<title>${title}</title>
<style>
text{font-family:Inter,-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif}
.name{font-size:19px;font-weight:700;fill:${c.text};text-anchor:middle}
.note{font-size:15px;fill:${c.quiet};text-anchor:middle}
.kind{font-size:15px;font-weight:700;fill:${c.text};text-anchor:middle}
${list.map((s) => `.old-${s.id}-a,.new-${s.id}-a`).join()}{opacity:0}
@media (prefers-reduced-motion:no-preference){
${rules.join('\n')}
}
${frames.join('\n')}
</style>
<defs><linearGradient id="ground" x2="0" y2="1"><stop stop-color="${c.top}"/><stop offset="1" stop-color="${c.ground}"/></linearGradient>
<radialGradient id="warm"><stop stop-color="#ffc861" stop-opacity=".75"/><stop offset="1" stop-color="#ffc861" stop-opacity="0"/></radialGradient></defs>
<rect width="${width}" height="${height}" rx="18" fill="url(#ground)"/>
<g fill="none" stroke="${c.wire}" stroke-width="2.5" stroke-linecap="round">
<g stroke-dasharray=".1 7">${wires.map((p) => `<path d="${curve(p)}"/>`).join('')}${end.looks === 'bridge' ? `<path d="${curve(last)}"/>` : ''}</g>
${end.looks === 'bridge' ? '' : `<path d="${curve(last)}"/>`}</g>
${chips.join('\n')}
${list.map((s) => DRAW[s.looks](s, c, s)).join('\n')}
${DRAW[hub.looks](hub, c)}
${DRAW[end.looks](end, c, list)}
${texts.map(([kind, x, y, text]) => (kind === 'kind' ? `<rect x="${x - text.length * 5.2 - 11}" y="${y - 19}" width="${text.length * 10.4 + 22}" height="28" rx="14" fill="${c.pill}" stroke="${c.wire}" stroke-width="1.5"/>` : '') + `<text class="${kind}" x="${x}" y="${y}">${text}</text>`).join('\n')}
</svg>
`
}

const place = (...spots) => spots.map(([x, y, size], i) => ({ ...SENSORS[i], x, y, size }))
const OVERVIEW = 'Sensors send readings to the bridge over ESP-NOW, and the bridge passes them on to Home Assistant over MQTT. A lamp that you switch in Home Assistant gets its command the other way.'
const RELAY = 'A far device reaches the bridge over ESP-NOW, through a relay between them.'

const PICTURES = {
  overview: {
    title: OVERVIEW, width: 800, height: 404, size: { shown: 1000, door: 15 },
    sensors: place([76, 104, 154], [204, 108, 184], [68, 254, 164], [204, 254, 150]),
    hub: { looks: 'bridge', x: 374, y: 186, size: 214 },
    end: { looks: 'tablet', x: 651, y: 194, size: 374 },
    bends: {
      t: [[170, 20], [310, 30]], p: [[270, 130], [330, 150]], d: [[180, 356], [330, 350]], l: [[270, 256], [330, 230]],
      last: [[440, 186], [530, 186]],
    },
    texts: [
      ['kind', 326, 48, 'ESP-NOW'], ['kind', 496, 148, 'MQTT'],
      ['name', 140, 362, 'Your devices'], ['note', 140, 384, 'sensors, switches, lights'],
      ['name', 380, 362, 'Bridge'], ['note', 380, 384, 'any ESP32 with Wi-Fi'],
      ['name', 656, 362, 'Home Assistant'], ['note', 656, 384, 'shows and controls them'],
    ],
  },
  'overview-narrow': {
    title: OVERVIEW, width: 360, height: 664, size: { shown: 360, door: 9 },
    sensors: place([48, 104, 118], [137, 98, 146], [218, 106, 126], [312, 104, 124]),
    hub: { looks: 'bridge', x: 180, y: 290, size: 210 },
    end: { looks: 'tablet', x: 178, y: 494, size: 456 },
    bends: {
      t: [[48, 200], [110, 250]], p: [[137, 180], [165, 220]], d: [[218, 180], [195, 220]], l: [[312, 200], [250, 250]],
      last: [[180, 350], [180, 420]],
    },
    texts: [
      ['name', 180, 32, 'Your devices'], ['kind', 60, 220, 'ESP-NOW'],
      ['name', 60, 296, 'Bridge'], ['note', 60, 317, 'any ESP32'], ['kind', 234, 378, 'MQTT'],
      ['name', 180, 644, 'Home Assistant'],
    ],
  },
  relay: {
    title: RELAY, width: 780, height: 300, size: { shown: 1000, door: 17 },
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
