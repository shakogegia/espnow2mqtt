// Draws the moving pictures of the README and the docs, for light and dark pages, wide and narrow.
// Run it after a change: node docs/images/diagrams.mjs
import { readFileSync, writeFileSync } from 'node:fs'

const THEMES = {
  light: {
    top: '#eff6fd', ground: '#dce9f7', text: '#17324d', quiet: '#46617c', wire: '#7fa9d1', pill: '#ffffff',
    page: '#e4eaf0', card: '#ffffff', ink: '#1c2833', soft: '#5d6b78', bar: '#ffffff',
    icons: { t: '#c44a2f', p: '#2f7d4f', d: '#a86a00', l: '#6d4fa8' },
  },
  dark: {
    top: '#1d2e41', ground: '#131f2d', text: '#eaf2fa', quiet: '#a5b8ca', wire: '#4f789f', pill: '#2a4159',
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
  tablet: { screen: [0.1861, 0.2816, 0.0556, 0, 0, 0.0547] },
  lampoff: { led: [0.4415, 0.762, 0.1236, 0.0238, -0.045, 0.0655] },
}
const HOUSE = 'M120.001 0c-3.787 0-7.573 1.499-10.444 4.49L12.211 105.905a25.921 25.921 0 0 0-2.098 2.501 35.25 35.25 0 0 0-1.96 2.942c-3.01 5.021-5.285 11.318-6.074 16.898-.03.21-.088.429-.11.636a27.355 27.355 0 0 0-.213 3.317v93.023a14.78 14.78 90 0 0 14.78 14.78h90.92L67.422 198.29a20.2 20.2 90 1 1 12.542-13.06l31.17 32.474V98.726a20.2 20.2 90 1 1 17.734 0v83.44l31.001-32.299a20.2 20.2 90 1 1 12.267 13.357l-43.269 45.082V240h94.9a14.479 14.479 90 0 0 14.478-14.479v-93.314c0-1.059-.069-2.168-.214-3.314-.7-5.73-3.06-12.327-6.183-17.537a35.801 35.801 0 0 0-1.955-2.937 26.271 26.271 0 0 0-2.102-2.506L130.444 4.486C127.573 1.494 123.786-.002 120.001 0'

const LOGOS = {
  bridge: readFileSync(new URL('../public/icon.svg', import.meta.url), 'utf8').trim().replace('<svg ', '<svg width="24" height="24" '),
  house: `<path transform="scale(.1)" d="${HOUSE}" fill="#18bcf2"/>`,
}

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
<text x="66" y="40" font-size="28" font-weight="700" fill="${c.ink}">My home</text>
${cards.join('\n')}
</g>`
}

const SENSORS = [
  { id: 't', looks: 'thermo', color: CORAL, icon: 'temperature', name: 'Bedroom', values: ['22.6 °C', '22.4 °C'] },
  { id: 'p', looks: 'plant', color: GREEN, icon: 'moisture', name: 'Plant', values: ['38 %', '64 %'] },
  { id: 'd', looks: 'door', color: YELLOW, icon: 'door', name: 'Door', values: ['Open', 'Closed'] },
  { id: 'l', looks: 'lamp', color: PURPLE, icon: 'lamp', name: 'Lamp', values: ['On', 'Off'] },
]

// Seconds: a new reading starts every STEP, and every device has two turns in the loop.
const STEP = 3
const FIRST = 1.2 // to the bridge or the relay
const PAUSE = 0.3
const SECOND = 1

const at = ([a, b, c, d], t) => [0, 1].map((i) =>
  (1 - t) ** 3 * a[i] + 3 * (1 - t) ** 2 * t * b[i] + 3 * (1 - t) * t * t * c[i] + t ** 3 * d[i])
const curve = (p) => `M${p[0]}C${p.slice(1).join(' ')}`
const ease = (t) => (t < 0.5 ? 2 * t * t : 1 - (2 - 2 * t) ** 2 / 2)

function draw({ title, width, height, size, sensors, hub, end, texts, bends, link }, c) {
  // The screen is light on every page, like Home Assistant's own default.
  const list = sensors.map((s) => ({ ...s, shown: THEMES.light.icons[s.id] }))
  const readings = list.filter((s) => s.looks !== 'lamp')
  const half = Math.max(STEP * readings.length, 6)
  const loop = half * 2
  const pc = (s, of) => `${round((s / of) * 100)}%`
  const rules = []
  const frames = []
  // Steps are seconds after the start, so that nothing has to cross the end of the loop.
  const animate = (name, seconds, start, steps) => {
    rules.push(`.${name}{animation:${name} ${round(seconds)}s linear ${round(start)}s infinite backwards}`)
    frames.push(`@keyframes ${name}{${steps.map(([times, css]) => `${[times].flat().map((t) => pc(t, seconds)).join()}{${css}}`).join('')}}`)
  }
  const show = (o) => `opacity:${o}`
  const pulse = (name, start, peak, hold, fade) =>
    animate(name, half, start, [[[0, half], show(0)], [[0.08, 0.08 + hold], show(peak)], [0.08 + hold + fade, show(0)]])
  // Two states: the first one shows from t on, for half a loop
  const change = (name, t) => {
    animate(`${name}-a`, loop, 0, [[[0, t], show(0)], [[t + 0.02, t + half], show(1)], [[t + half + 0.02, loop], show(0)]])
    animate(`${name}-b`, loop, 0, [[[0, t], show(1)], [[t + 0.02, t + half], show(0)], [[t + half + 0.02, loop], show(1)]])
  }
  const chips = []
  // Something goes along one or more lines, with a short stop out of sight between two of them.
  const travel = (name, start, lines, inside) => {
    const steps = [[0, `${show(0)};transform:translate(${lines[0].path[lines[0].back ? 3 : 0].map(round).join('px,')}px)`]]
    let time = 0
    for (const { path, back, takes } of lines) {
      for (let k = 0; k <= 8; k++) {
        const [x, y] = at(path, back ? 1 - ease(k / 8) : ease(k / 8))
        steps.push([time + 0.02 + (takes * k) / 8, `${show(1)};transform:translate(${round(x)}px,${round(y)}px)`])
      }
      time += takes + PAUSE
    }
    const gone = steps.at(-1)[1].replace(show(1), show(0))
    steps.push([[time - PAUSE + 0.04, half], gone])
    animate(name, half, start, steps)
    chips.push(`<g class="${name}" opacity="0">${inside}</g>`)
  }
  const chip = (id, texts, color) => {
    const w = Math.max(...texts.map((t) => t.length)) * 8 + 20
    return `<rect x="${-w / 2}" y="-13" width="${w}" height="26" rx="13" fill="${color}"/>${
      pair(`old-${id}`, texts, 'y="5" font-size="15" font-weight="700" text-anchor="middle" fill="#fff"')}`
  }
  const answer = `<circle r="11" fill="${c.pill}" stroke="#22a565" stroke-width="2"/><path d="M-4.5 .5l3 3 6-6.5" fill="none" stroke="#22a565" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round"/>`

  // The second line has two lanes when it is MQTT, one for each way. They part under the bridge.
  const second = (side) => [[hub.x, hub.y], ...bends.last, [end.x, end.y]]
    .map(([x, y], i) => (link && i ? [x + link.apart[0] * side, y + link.apart[1] * side] : [x, y]))
  const there = { path: second(-1), takes: SECOND }
  const back = { path: second(1), takes: SECOND, back: true }
  const first = (s) => ({ path: [s.from ?? [s.x, s.y], ...bends[s.id], [hub.x, hub.y]], takes: FIRST })

  const passes = []
  readings.forEach((s, i) => {
    const start = i * STEP + 0.25
    const line = first(s)
    travel(`go-${s.id}`, start, [line, there], chip(s.id, s.values.map((v) => v.replace(' °C', '°')), s.color))
    // The bridge answers every packet, through the relay if there is one.
    const arrived = start + FIRST + PAUSE
    if (link) travel(`ok-${s.id}`, arrived, [{ ...line, back: true }], answer)
    else travel(`ok-${s.id}`, arrived + SECOND + PAUSE, [back, { ...line, back: true }], answer)
    passes.push(arrived - 0.2)
    pulse(`lit-${s.id}`, start - 0.25, 1, 0.8, 0.5)
    change(`old-${s.id}`, start - 0.2)
    if (link) {
      change(`new-${s.id}`, arrived + SECOND)
      pulse(`got-${s.id}`, arrived + SECOND, 0.22, 0.3, 1.2)
    }
    if (s.looks === 'door') {
      const open = `transform:translate(${size.door}px,${round(size.door * 0.19)}px)`
      animate('door', loop, start - 0.45, [[[0, half + 0.25, loop], 'transform:none'], [[0.25, half], open]])
    }
  })

  // The other way: a tap in Home Assistant, the lamp follows, and its answer goes back.
  const lamp = list.find((s) => s.looks === 'lamp')
  if (lamp) {
    const start = STEP * 0.6 + 0.25
    const line = first(lamp)
    const arrived = start + SECOND + PAUSE + FIRST
    travel('go-l', start, [back, { ...line, back: true }], chip('l', lamp.values, BLUE))
    travel('ok-l', arrived + 0.1, [line, there], answer)
    passes.push(start + SECOND - 0.1)
    change('old-l', start - 0.2)
    change('new-l', start - 0.2)
    animate('knob', loop, start - 0.25, [[[0, half + 0.15, loop], 'transform:none'], [[0.15, half], 'transform:translateX(30px)']])
    pulse('tap', start - 0.4, 0.28, 0.1, 0.3)
    pulse('lit-l', arrived - 0.05, 1, 0.3, 0.3)
    pulse('got-l', arrived + 0.1 + FIRST + PAUSE + SECOND, 0.22, 0.3, 1.2)
    animate('on-b', loop, 0, [[[0, arrived - 0.05, arrived + half + 0.1, loop], show(0)], [[arrived + 0.1, arrived + half - 0.05], show(1)]])
  }

  // The light of the hub, and of the bridge behind a relay, at everything that passes
  const blink = (id, times) => animate(`lit-${id}`, half, 0, [
    [[0, half], show(0)],
    ...times.sort((a, b) => a - b).flatMap((t) => [[t, show(0)], [[t + 0.1, t + 0.3], show(1)], [t + 0.6, show(0)]]),
  ])
  blink(hub.looks === 'plug' ? 'relay' : 'bridge', passes)
  if (!link) blink('bridge', passes.map((t) => t + PAUSE + SECOND))

  // An arrow for each way between the bridge and Home Assistant
  const lane = (side) => {
    const [a, b] = link.shown.map(([x, y]) => [x + link.apart[0] * side, y + link.apart[1] * side])
    const [from, to] = side < 0 ? [a, b] : [b, a]
    const [dx, dy] = [Math.sign(to[0] - from[0]), Math.sign(to[1] - from[1])]
    const wing = (n) => `${to[0] - 8 * dx + 6 * n * dy} ${to[1] - 8 * dy + 6 * n * dx}`
    return `<path d="M${from}L${to}M${wing(1)}L${to}L${wing(-1)}"/>`
  }
  const WRITE = {
    name: (x, y, text) => `<text class="name" x="${x}" y="${y}">${text}</text>`,
    note: (x, y, text) => `<text class="note" x="${x}" y="${y}">${text}</text>`,
    // The kind of a line. It sits on the line, or is tied to it when the line is too short for that.
    kind: (x, y, text, to) => (to ? `<path d="M${x} ${y}V${to}" stroke="${c.wire}" stroke-width="2"/><circle cx="${x}" cy="${to}" r="4" fill="${c.wire}"/>` : '') + `<rect x="${round(x - text.length * 5.2 - 11)}" y="${y - 19}" width="${round(text.length * 10.4 + 22)}" height="28" rx="14" fill="${c.pill}" stroke="${c.wire}" stroke-width="1.5"/><text class="kind" x="${x}" y="${y}">${text}</text>`,
    // A name with its logo, tied to the object above it
    tag: (x, y, text, logo, from) => {
      const w = text.length * 9.6 + 66
      return `<path d="M${x} ${from}V${y - 24}" stroke="${c.text}" stroke-width="2"/><circle cx="${x}" cy="${from}" r="4" fill="${c.text}"/>
<rect x="${round(x - w / 2)}" y="${y - 24}" width="${round(w)}" height="36" rx="18" fill="${c.pill}" stroke="${c.text}" stroke-width="1.5"/>
<g transform="translate(${round(x - w / 2 + 11)} ${y - 18})">${LOGOS[logo]}</g><text class="name" x="${x + 17}" y="${y + 0.5}">${text}</text>`
    },
  }

  return `<svg xmlns="http://www.w3.org/2000/svg" width="${size.shown}" height="${Math.round((size.shown * height) / width)}" viewBox="0 0 ${width} ${height}" role="img">
<title>${title}</title>
<style>
text{font-family:Inter,-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif}
.name{font-size:18px;font-weight:700;fill:${c.text};text-anchor:middle}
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
<g fill="none" stroke="${c.wire}" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">
<g stroke-dasharray=".1 7">${[...list.map(first), ...(link ? [] : [there])].map(({ path }) => `<path d="${curve(path)}"/>`).join('')}</g>
${link ? lane(-1) + lane(1) : ''}</g>
${chips.join('\n')}
${list.map((s) => DRAW[s.looks](s, c, s)).join('\n')}
${DRAW[hub.looks](hub, c)}
${DRAW[end.looks](end, THEMES.light, list)}
${texts.map(([kind, ...rest]) => WRITE[kind](...rest)).join('\n')}
</svg>
`
}

// A line starts in the middle of a device, or at its fourth value.
const place = (...spots) => spots.map(([x, y, size, from], i) => ({ ...SENSORS[i], x, y, size, from }))
const OVERVIEW = 'Sensors send readings to the bridge over ESP-NOW, and the bridge passes them on to Home Assistant over MQTT. A lamp that you switch in Home Assistant gets its command the other way.'
const RELAY = 'A far device reaches the bridge over ESP-NOW, through a relay between them.'

const PICTURES = {
  overview: {
    title: OVERVIEW, width: 800, height: 408, size: { shown: 1000, door: 15 },
    sensors: place([76, 116, 154, [108, 70]], [204, 117, 184], [68, 266, 164, [84, 222]], [204, 268, 150]),
    hub: { looks: 'bridge', x: 360, y: 200, size: 214 },
    end: { looks: 'tablet', x: 656, y: 198, size: 382 },
    bends: {
      t: [[140, -6], [300, -12]], p: [[270, 142], [320, 164]], d: [[110, 188], [230, 198]], l: [[270, 272], [320, 252]],
      last: [[420, 200], [530, 200]],
    },
    link: { apart: [0, 28], shown: [[444, 200], [514, 200]] },
    texts: [
      ['kind', 312, 102, 'ESP-NOW'], ['kind', 480, 205, 'MQTT'],
      ['name', 138, 360, 'Your devices'], ['note', 138, 386, 'sensors, switches, lights'],
      ['tag', 372, 342, 'espnow2mqtt bridge', 'bridge', 244], ['note', 372, 386, 'any ESP32 with Wi-Fi'],
      ['tag', 656, 342, 'Home Assistant', 'house', 288], ['note', 656, 386, 'shows and controls them'],
    ],
  },
  'overview-narrow': {
    title: OVERVIEW, width: 360, height: 716, size: { shown: 360, door: 9 },
    sensors: place([48, 104, 118], [137, 98, 146], [218, 106, 126], [312, 104, 124]),
    hub: { looks: 'bridge', x: 170, y: 286, size: 210 },
    end: { looks: 'tablet', x: 180, y: 560, size: 470 },
    bends: {
      t: [[48, 200], [100, 250]], p: [[137, 180], [155, 220]], d: [[218, 180], [195, 220]], l: [[312, 200], [250, 250]],
      last: [[180, 370], [180, 460]],
    },
    link: { apart: [-58, 0], shown: [[180, 394], [180, 436]] },
    texts: [
      ['name', 180, 32, 'Your devices'], ['kind', 83, 222, 'ESP-NOW'],
      ['tag', 180, 374, 'espnow2mqtt bridge', 'bridge', 332], ['kind', 180, 420, 'MQTT'],
      ['tag', 180, 694, 'Home Assistant', 'house', 662],
    ],
  },
  relay: {
    title: RELAY, width: 780, height: 296, size: { shown: 1000, door: 17 },
    sensors: place([134, 114, 176]),
    hub: { looks: 'plug', x: 390, y: 114, size: 176 },
    end: { looks: 'bridge', x: 640, y: 112, size: 220 },
    bends: { t: [[210, 80], [310, 80]], last: [[470, 80], [560, 80]] },
    texts: [
      ['kind', 261, 52, 'ESP-NOW', 88], ['kind', 515, 52, 'ESP-NOW', 88],
      ['name', 134, 248, 'Far device'], ['note', 134, 272, 'too far for the bridge'],
      ['name', 390, 248, 'Relay'], ['note', 390, 272, 'a device on mains power'],
      ['tag', 652, 230, 'espnow2mqtt bridge', 'bridge', 158], ['note', 652, 272, 'an ESP32, always on'],
    ],
  },
}

for (const [name, picture] of Object.entries(PICTURES)) {
  for (const [theme, colors] of Object.entries(THEMES)) {
    writeFileSync(new URL(`${name}-${theme}.svg`, import.meta.url), draw(picture, colors))
  }
}
