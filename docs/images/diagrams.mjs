// Draws the moving pictures of the README and the docs, each for a light and a dark page.
// Run it after a change: node docs/images/diagrams.mjs
import { writeFileSync } from 'node:fs'

const THEMES = {
  light: {
    ground: '#e3eefa', text: '#17324d', quiet: '#46617c', rail: '#bcd5ee', shadow: '#c4d8ec',
    body: '#ffffff', edge: '#d5e0eb', lcd: '#dfe8e2', ink: '#1d2b36',
    screen: '#ffffff', flash: '#d3e7fb', graph: '#bcd9f5', bezel: '#22303d',
    board: '#1f6fbf', boardEdge: '#18588f', accent: '#0b5cad',
  },
  dark: {
    ground: '#172534', text: '#eaf2fa', quiet: '#a5b8ca', rail: '#33506d', shadow: '#101b27',
    body: '#e4eaf0', edge: '#b3c0cc', lcd: '#c9d5cd', ink: '#1d2b36',
    screen: '#1f2f40', flash: '#2c4d6e', graph: '#3a628a', bezel: '#070d13',
    board: '#2f7fd0', boardEdge: '#225f9e', accent: '#2f86dc',
  },
}

const WIDTH = 520
const HEIGHT = 178
const MIDDLE = 66
// A reading takes one half of the loop. The next one, with the other value, takes the other half.
const HALF = 2.4
const VALUES = ['22.6', '22.4']

// Both values, one on top of the other
const values = (name, x, y, unit = '') =>
  VALUES.map((v, i) => `<text class="${name} ${name}-${i}" x="${x}" y="${y}">${v}${unit}</text>`).join('')

const DRAW = {
  // A thermometer with a small display
  sensor: (x, y, c) => `<rect x="${x - 40}" y="${y - 36}" width="80" height="80" rx="20" fill="${c.shadow}"/>
<rect x="${x - 40}" y="${y - 40}" width="80" height="80" rx="20" fill="${c.edge}"/>
<rect x="${x - 40}" y="${y - 40}" width="80" height="77" rx="20" fill="${c.body}"/>
<rect x="${x - 30}" y="${y - 28}" width="60" height="42" rx="8" fill="${c.lcd}"/>
${values('lcd', x, y + 1)}
<circle class="blink" cx="${x}" cy="${y + 25}" r="3.5" fill="#22b06a"/>`,

  // A development board: the module with its antenna, two buttons and the USB socket
  board: (x, y, c, last) => `<rect x="${x - 25}" y="${y - 38}" width="50" height="84" rx="7" fill="${c.shadow}"/>
<rect x="${x - 25}" y="${y - 42}" width="50" height="84" rx="7" fill="${c.boardEdge}"/>
<rect x="${x - 25}" y="${y - 42}" width="50" height="81" rx="7" fill="${c.board}"/>
<path d="M${x - 14} ${y - 27}v-8h7v8h7v-8h7v8h7v-8" fill="none" stroke="#f3cf73" stroke-width="2.5" stroke-linejoin="round"/>
<rect x="${x - 16}" y="${y - 23}" width="32" height="32" rx="3" fill="#aebbc7"/>
<rect x="${x - 16}" y="${y - 23}" width="32" height="30" rx="3" fill="#dbe3ea"/>
<path d="M${x - 21} ${y - 20}v46M${x + 21} ${y - 20}v46" stroke="#f3cf73" stroke-width="3" stroke-dasharray="3 3.5"/>
<circle class="blink ${last ? 'last' : 'late'}" cx="${x}" cy="${y + 18}" r="3.5" fill="#6dffb0"/>
<rect x="${x - 9}" y="${y + 29}" width="18" height="15" rx="3" fill="#c3ced8"/>`,

  // A tablet on the wall, with one card
  tablet: (x, y, c) => `<rect x="${x - 66}" y="${y - 38}" width="132" height="84" rx="12" fill="${c.shadow}"/>
<rect x="${x - 66}" y="${y - 42}" width="132" height="84" rx="12" fill="${c.bezel}"/>
<rect x="${x - 60}" y="${y - 36}" width="120" height="72" rx="7" fill="${c.screen}"/>
<rect class="flash" x="${x - 60}" y="${y - 36}" width="120" height="72" rx="7" fill="${c.flash}"/>
<path d="M${x - 60} ${y + 25}c14 0 16-8 30-8s18 7 32 5 16-12 30-12 14 3 28 1V${y + 29}a7 7 0 0 1-7 7H${x - 53}a7 7 0 0 1-7-7z" fill="${c.graph}"/>
<text class="room" x="${x - 49}" y="${y - 18}">Living room</text>
${values('shown', x - 49, y + 9, ' °C')}`,

  // A smart plug
  plug: (x, y, c) => `<rect x="${x - 37}" y="${y - 33}" width="74" height="74" rx="37" fill="${c.shadow}"/>
<circle cx="${x}" cy="${y}" r="37" fill="${c.edge}"/><ellipse cx="${x}" cy="${y - 1.5}" rx="37" ry="35.5" fill="${c.body}"/>
<circle cx="${x}" cy="${y}" r="23" fill="${c.edge}"/><circle cx="${x}" cy="${y + 2}" r="21" fill="${c.lcd}"/>
<circle cx="${x - 9}" cy="${y + 1}" r="3.5" fill="${c.ink}"/><circle cx="${x + 9}" cy="${y + 1}" r="3.5" fill="${c.ink}"/>
<circle class="blink late" cx="${x}" cy="${y - 29}" r="3" fill="#22b06a"/>`,
}

function draw({ title, parts, links }, c) {
  const from = parts[0].x
  const to = parts.at(-1).x
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${WIDTH}" height="${HEIGHT}" viewBox="0 0 ${WIDTH} ${HEIGHT}" role="img">
<title>${title}</title>
<style>
text{font-family:Inter,-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif;font-size:14px;fill:${c.quiet};text-anchor:middle}
.name{font-size:17px;font-weight:700;fill:${c.text}}
.kind{font-size:13px;font-weight:600}
.lcd{font-size:23px;font-weight:700;letter-spacing:-.5px;fill:${c.ink}}
.room{font-size:12px;text-anchor:start}
.shown{font-size:25px;font-weight:700;letter-spacing:-.5px;fill:${c.text};text-anchor:start}
.carried{font-size:14px;font-weight:700;fill:#fff}
.lcd-1,.shown-1,.carried-1,.flash{opacity:0}
.packet{transform:translateX(${(from + parts[1].x) / 2 + 6}px)}
@media (prefers-reduced-motion:no-preference){
.packet{animation:fly ${HALF}s cubic-bezier(.45,.1,.55,.9) infinite}
.blink{animation:blink ${HALF}s infinite}
.blink.late,.blink.last{animation-name:blink-late}
.blink.last{animation-delay:.5s}
.flash{animation:flash ${HALF}s infinite}
.lcd,.carried{animation:sent ${HALF * 2}s infinite}
.shown{animation:arrive ${HALF * 2}s infinite}
.lcd-1,.carried-1,.shown-1{animation-delay:-${HALF}s}
}
@keyframes fly{0%,6%{transform:translateX(${from}px)}46%{transform:translateX(${to}px)}52%,100%{transform:translateX(${to + 90}px)}}
@keyframes blink{0%,22%{opacity:1}34%,94%{opacity:.25}}
@keyframes blink-late{0%,22%{opacity:.25}26%,38%{opacity:1}50%,100%{opacity:.25}}
@keyframes flash{0%,46%{opacity:0}50%{opacity:1}85%,100%{opacity:0}}
@keyframes sent{0%,49%{opacity:1}50%,99%{opacity:0}100%{opacity:1}}
@keyframes arrive{0%,25%{opacity:0;transform:translateY(8px)}28%,73%{opacity:1;transform:none}75%{opacity:0;transform:translateY(-8px)}76%,100%{opacity:0;transform:translateY(8px)}}
</style>
<defs><linearGradient id="trail"><stop stop-color="${c.accent}" stop-opacity="0"/><stop offset="1" stop-color="${c.accent}" stop-opacity=".55"/></linearGradient>
<clipPath id="rail"><rect x="${from}" y="0" width="${to - from}" height="${HEIGHT}"/></clipPath></defs>
<rect width="${WIDTH}" height="${HEIGHT}" rx="16" fill="${c.ground}"/>
<path d="M${from} ${MIDDLE}H${to}" stroke="${c.rail}" stroke-width="6"/>
<g clip-path="url(#rail)"><g class="packet"><rect x="-84" y="${MIDDLE - 3}" width="72" height="6" fill="url(#trail)"/>
<rect x="-24" y="${MIDDLE - 14}" width="48" height="28" rx="14" fill="${c.accent}"/>${values('carried', 0, MIDDLE + 5, '°')}</g></g>
${links.map(({ x, kind }) => `<text class="kind" x="${x}" y="${MIDDLE - 25}">${kind}</text>`).join('\n')}
${parts.map((p) => DRAW[p.looks](p.x, MIDDLE, c, p === parts.at(-1))).join('\n')}
${parts.map((p) => `<text class="name" x="${p.x}" y="139">${p.name}</text><text x="${p.x}" y="159">${p.note}</text>`).join('\n')}
</svg>
`
}

const PICTURES = {
  overview: {
    title: 'A device sends a reading to the bridge over ESP-NOW. The bridge passes it on to Home Assistant over MQTT.',
    parts: [
      { looks: 'sensor', x: 88, name: 'Device', note: 'sleeps between reports' },
      { looks: 'board', x: 258, name: 'Bridge', note: 'an ESP32, always on' },
      { looks: 'tablet', x: 428, name: 'Home Assistant', note: 'with your MQTT broker' },
    ],
    links: [{ x: 180, kind: 'ESP-NOW' }, { x: 322, kind: 'MQTT' }],
  },
  relay: {
    title: 'A far device reaches the bridge over ESP-NOW, through a relay between them.',
    parts: [
      { looks: 'sensor', x: 88, name: 'Far device', note: 'too far for the bridge' },
      { looks: 'plug', x: 260, name: 'Relay', note: 'runs on mains power' },
      { looks: 'board', x: 432, name: 'Bridge', note: 'an ESP32, always on' },
    ],
    links: [{ x: 175, kind: 'ESP-NOW' }, { x: 352, kind: 'ESP-NOW' }],
  },
}

for (const [name, picture] of Object.entries(PICTURES)) {
  for (const [theme, colors] of Object.entries(THEMES)) {
    writeFileSync(new URL(`${name}-${theme}.svg`, import.meta.url), draw(picture, colors))
  }
}
