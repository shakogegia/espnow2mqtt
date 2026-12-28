import assert from 'node:assert/strict'
import { readFileSync, readdirSync, writeFileSync } from 'node:fs'
import { test } from 'node:test'
import { compare, convert, keyFrom } from '../.vitepress/theme/convert.ts'

// Each folder in configs has a config for Wi-Fi and what becomes of it. `make test-yaml` gives both to ESPHome.
// After a change on purpose, UPDATE=1 npm test writes the results anew. Then read the difference.
const CONFIGS = new URL('configs/', import.meta.url)
const file = (name: string) => readFileSync(new URL(name, CONFIGS), 'utf8')

const todos = (text: string) => convert(text).todos.map(({ line, text }) => (line ? `${line}: ${text}` : text))
const ESP = 'esphome:\n  name: a\n\nesp32:\n  variant: esp32\n'
const WIFI = 'wifi:\n  ssid: a\n'

for (const name of readdirSync(CONFIGS)) {
  test(`the config ${name}`, () => {
    const before = file(`${name}/before.yaml`)
    const result = convert(before)
    assert.equal(result.problem, undefined)
    if (process.env.UPDATE) writeFileSync(new URL(`${name}/after.yaml`, CONFIGS), result.text)
    assert.equal(result.text, file(`${name}/after.yaml`))
    // Nothing is left to change.
    assert.equal(convert(result.text).text, result.text)
    // The comparison has every line of both.
    const rows = compare(before, result.text)
    const side = (sign: string) => rows.filter((row) => row.sign !== sign).map((row) => `${row.text}\n`).join('')
    assert.equal(side('+'), before)
    assert.equal(side('-'), result.text)
  })
}

test('the example of the guide', () => {
  const page = readFileSync(new URL('../esphome.md', import.meta.url), 'utf8')
  const lines = /```diff\n([^]*?)```/.exec(page)![1].trimEnd().split('\n')
  const side = (sign: string) => lines.filter((line) => line[0] !== sign).map((line) => `${line.slice(1)}\n`).join('')
  const result = convert(side('+'))
  assert.equal(result.text, side('-'))
  assert.deepEqual(result.todos, [])
})

test('the key of the ESP-NOW page', () => {
  const key = `B${'a+/'.repeat(28)}Zz=`
  assert.equal(key.length, 88)
  assert.equal(keyFrom(`#key=${encodeURIComponent(key)}`), key)
  assert.equal(keyFrom(`#key=${key}`), key)
  for (const hash of ['', '#what-comes-next', '#key=', `#key=${encodeURIComponent(`${key}"\n`)}`]) assert.equal(keyFrom(hash), undefined)

  const updates = `espnow2mqtt_device:\n  updates:\n    public_key: "${key}"\n`
  const { text, changes } = convert(ESP + WIFI, key)
  assert.ok(text.includes(updates))
  assert.ok(changes.some((change) => change.startsWith('`updates` is new')))
  assert.equal(convert(text, key).text, text)
  assert.ok(convert(file('wall-panel/before.yaml'), key).text.includes(updates))
  // Its owner has to accept the risk of an ESP8266, and a part of a config is for several devices
  for (const other of ['esphome:\n  name: a\n\nesp8266:\n  board: d1_mini\n' + WIFI, WIFI]) {
    assert.equal(convert(other, key).text, convert(other).text)
  }
})

test('what the person still has to do is on the right line', () => {
  const lines = file('doorbell/after.yaml').split('\n')
  const found = convert(file('doorbell/before.yaml')).todos.flatMap(({ line }) => (line ? lines[line - 1].trim() : []))
  assert.deepEqual(found, [
    'ESP_LOGI("bell", "Signal: %.0f", id(signal_db).state);',
  ])
})

test('nothing to do for the common configs', () => {
  for (const name of ['climate-sensor', 'desk-light', 'flow', 'garden-relay', 'sleeping-meter', 'thermostat', 'wall-panel']) {
    assert.deepEqual(convert(file(`${name}/before.yaml`)).todos, [], name)
  }
})

test('Home Assistant only asks if the device uses it', () => {
  assert.equal(convert(file('wall-panel/before.yaml')).asks, true)
  assert.equal(convert(file('climate-sensor/before.yaml')).asks, false)
})

test('what can’t be changed at all', () => {
  const problem = (text: string) => convert(text).problem
  assert.match(problem('')!.text, /no ESPHome config/)
  assert.match(problem('Hello, how are you?')!.text, /no ESPHome config/)
  assert.match(problem('- a\n- b\n')!.text, /no ESPHome config/)
  assert.equal(problem('esphome:\n  name: a\n  comment: "b\napi:\n')!.line, 5)
  assert.match(problem('a: 1\n---\nb: 1\n')!.text, /multiple documents/)
  assert.match(problem(`${ESP}espnow2mqtt:\n  id: bridge\n`)!.text, /config of a bridge/)
  assert.match(problem('esphome:\n  name: a\nrp2040:\n  board: rpipicow\n')!.text, /`rp2040`/)
  assert.match(problem('esphome:\n  name: a\nlibretuya:\n  board: generic-bk7231t-qfn32-tuya\n')!.text, /`libretuya`/)
  assert.equal(problem('esphome:\n  name: a\nesp32:\n  variant: esp32h2\n')!.line, 4)
  assert.match(problem('esphome:\n  name: a\nesp32:\n  board: esp32-p4-evboard\n')!.text, /no Wi-Fi radio/)
})

test('a device that needs the network should stay on it', () => {
  assert.match(convert(`${ESP}${WIFI}api:\nbluetooth_proxy:\n  active: true\n`).stay!, /`bluetooth_proxy`/)
  assert.equal(convert(`${ESP}${WIFI}`).stay, undefined)
})

test('a config that is changed already stays the same', () => {
  const done = file('wall-panel/after.yaml')
  assert.deepEqual(convert(done).changes, [])
})

test('sections that are there already stay as they are', () => {
  const sensor = 'sensor:\n  - platform: homeassistant\n    id: x\n    entity_id: sensor.x\n'
  const text = `${ESP}\nespnow2mqtt_device:\n  expire_after: 30min\n\n${WIFI}\n${sensor}`
  const { text: after, todos: left } = convert(text)
  assert.match(after, /^espnow2mqtt_device:\n  expire_after: 30min\n/m)
  assert.equal(after.match(/^espnow2mqtt_device:/gm)!.length, 1)
  assert.match(after, /^  - platform: espnow2mqtt_device\n    id: x\n    entity_id: sensor\.x\n/m)
  assert.deepEqual(left, [])

  assert.match(todos(`${ESP}${WIFI}external_components: github://a/b\n`).join(), /to your `external_components`/)
})

test('comments', () => {
  const text = `# My device\n${ESP}\n# Stays\n\n# About Wi-Fi\n${WIFI}  # password: b\n\n  # ap:\n\n# About the log\nlogger:   # quiet\n`
  assert.equal(
    convert(text).text.replace(/external_components:[^]*?_device:\n\n/, ''),
    `# My device\n${ESP}\n# Stays\n\n# About the log\nlogger:   # quiet\n`,
  )
})

test('files that the page can’t see', () => {
  const found = todos(`${ESP}${WIFI}sensor: !include sensors.yaml\nswitch:\n  - !include {file: relay.yaml, vars: {pin: 4}}\n`)
  assert.equal(found.length, 2)
  assert.match(found[0], /^14: .*`sensors\.yaml`/)
  assert.match(found[1], /^16: .*`relay\.yaml`/)
  assert.match(todos(`<<: !include common.yaml\n${ESP}`).join(), /^1: .*`packages:`/)
})

test('a file for other configs doesn’t get the component', () => {
  const { text, todos } = convert(`logger:\n\n${WIFI}\nsensor:\n  - platform: uptime\n    name: Uptime\n`)
  assert.equal(text, 'logger:\n\nsensor:\n  - platform: uptime\n    name: Uptime\n')
  assert.match(todos[0].text, /only a part/)
  assert.equal(convert('- platform: wifi_signal\n  name: a\n- platform: uptime\n  name: b\n').text, '- platform: uptime\n  name: b\n')
})

test('a state that the bridge can’t read stays', () => {
  const sensor = (more: string) => `${ESP}${WIFI}sensor:\n  - platform: homeassistant\n    id: x\n${more}`
  for (const [more, todo] of [
    ['    entity_id: Sensor.X\n', /still reads `Sensor.X`/],
    ['    entity_id: sensor.x\n    attribute: Total kWh\n', /attribute `Total kWh`/],
  ] as const) {
    const result = convert(sensor(more))
    assert.match(result.todos.map(({ text }) => text).join(), todo)
    assert.match(result.text, /- platform: homeassistant\n/)
  }
  assert.match(convert(sensor('    entity_id: ${what}\n')).text, /- platform: espnow2mqtt_device\n    id: x\n    entity_id: \$\{what\}\n/)
})

test('what controls Home Assistant does it through the bridge', () => {
  const entity = (domain: string, more: string) => convert(`${ESP}${WIFI}${domain}:\n  - platform: homeassistant\n    id: x\n${more}`)
  const left = (result: ReturnType<typeof convert>) => result.todos.map(({ text }) => text).join()

  for (const [domain, wanted] of [
    ['switch', 'light.desk'],
    ['number', 'input_number.target'],
    ['button', 'input_button.bell'],
    ['text', 'input_text.note'],
    ['switch', '${lamp}'],
  ]) {
    const result = entity(domain, `    entity_id: ${wanted}\n`)
    assert.ok(result.text.endsWith(`${domain}:\n  - platform: espnow2mqtt_device\n    id: x\n    entity_id: ${wanted}\n`), domain)
    assert.deepEqual(result.todos, [], domain)
    assert.equal(result.asks, true)
  }

  // The bridge doesn't ask Home Assistant for the options
  const select = entity('select', '    entity_id: input_select.mode\n    max_options: 4\n    options_buffer_size: 64\n')
  assert.ok(select.text.endsWith('select:\n  - platform: espnow2mqtt_device\n    id: x\n    entity_id: input_select.mode\n'))
  assert.match(left(select), /needs its `options`/)

  // A blind is neither on nor off
  const cover = entity('switch', '    entity_id: cover.blind\n')
  assert.match(cover.text, /- platform: homeassistant\n/)
  assert.match(left(cover), /still controls `cover.blind` over Wi-Fi.*a `switch` takes `automation`/)

  const light = entity('light', '    entity_id: light.desk\n')
  assert.doesNotMatch(light.text, /light/)
  assert.match(left(light), /controlled `light.desk`.*A `switch` with the platform `espnow2mqtt_device`/)
})

test('several things that go from the start of an item', () => {
  const item = (dash: string, more: string) =>
    convert(`${ESP}${WIFI}sensor:\n${dash}state_topic: a/b\n${more}`).text.split('\nsensor:\n')[1]
  assert.equal(item('  - ', '    qos: 1\n    platform: adc\n    pin: 3\n'), '  - platform: adc\n    pin: 3\n')
  assert.equal(item('-   ', '    qos: 1\n    pin: 3\n    platform: adc\n'), '-   pin: 3\n    platform: adc\n')
})

test('a state of Home Assistant with its name in front of the platform', () => {
  const sensor = '  - entity_id: sensor.x\n    attribute: humidity\n    platform: homeassistant\n    id: x\n'
  assert.equal(
    convert(`${ESP}${WIFI}sensor:\n${sensor}`).text.split('\nsensor:\n')[1],
    sensor.replace('homeassistant', 'espnow2mqtt_device'),
  )
})

test('several things that go from the end of a line in the short form', () => {
  const line = (text: string) => convert(`${ESP}${WIFI}sensor:\n  - ${text}\n`).text.trim().split('\n').at(-1)!.slice(4)
  assert.equal(
    line('{platform: homeassistant, id: rain, entity_id: weather.home, attribute: humidity}'),
    '{platform: espnow2mqtt_device, id: rain, entity_id: weather.home, attribute: humidity}',
  )
  assert.equal(line('{platform: adc, pin: 3, qos: 1, retain: false, state_topic: a/b}'), '{platform: adc, pin: 3}')
  assert.equal(line('{platform: adc, qos: 1, pin: 3, retain: false, state_topic: a/b }'), '{platform: adc, pin: 3 }')
})

test('actions of the API go under the device', () => {
  const api = (actions: string, more = '') => `${ESP}${WIFI}api:\n  encryption:\n    key: abc\n  services:\n${actions}${more}`
  const show = '    - service: show\n      variables:\n        line: string\n        seconds: int\n      then:\n        - logger.log: x\n'
  const beep = '    # twice\n    - action: beep\n      then:\n        - if:\n            condition: api.connected\n            then:\n              - homeassistant.service:\n                  service: light.turn_on\n                  data:\n                    entity_id: light.hall\n'
  const { text, changes, todos: left } = convert(api(show + beep))
  assert.match(
    text,
    /\nespnow2mqtt_device:\n  actions:\n    - action: show\n      variables:\n        line: string\n        seconds: int\n      then:\n        - logger.log: x\n    # twice\n    - action: beep\n      then:\n        - if:\n            condition: espnow2mqtt_device.connected\n            then:\n              - espnow2mqtt_device.call:\n                  action: light.turn_on\n                  entity_id: light.hall\n/,
  )
  assert.doesNotMatch(text, /api:|services:|encryption/)
  assert.match(changes.join(), /can still call `show`, `beep`. They are under `actions` of `espnow2mqtt_device` now/)
  assert.deepEqual(left.map((todo) => todo.text), ['In Home Assistant, `show`, `beep` have new names. Change the automations that use them.'])
  assert.match(convert(api(show)).todos[0].text, /`show` has a new name. Change the automations that use it/)
})

test('actions of the API that the device can’t take stay a thing to do', () => {
  const api = (actions: string, more = '') => `${ESP}${WIFI}api:\n  actions:\n${actions}${more}`
  const item = (more: string) => `    - action: show\n${more}      then:\n        - logger.log: x\n`
  const advice = /could call `show`(, `show`)? on this device. Put (it|them) under `actions` of `espnow2mqtt_device`/i
  for (const actions of [
    item('      variables:\n        codes: int[]\n'),
    item('      supports_response: only\n'),
    item('') + item(''),
    '    - action: Show\n      then:\n        - logger.log: x\n',
  ]) {
    const { text, todos: left } = convert(api(actions))
    assert.match(left.map((todo) => todo.text).join(), advice, actions)
    assert.doesNotMatch(text, /actions:|logger\.log/, actions)
  }
  // A section that is there already stays as its owner wrote it
  const own = convert(api(item(''), 'espnow2mqtt_device:\n  id: bridge\n'))
  assert.match(own.todos.map((todo) => todo.text).join(), advice)
  assert.doesNotMatch(own.text, /actions:/)
  const two = api(item('') + '    - service: beep\n      variables:\n        codes: int[]\n      then:\n        - logger.log: y\n')
  assert.match(todos(two).join(), /could call `show`, `beep` on this device. Put them under `actions`/)
})

test('an action for several entities is one action for each of them', () => {
  const press = (actions: string) => `${ESP}${WIFI}api:\nbutton:\n  - platform: template\n    name: B\n    on_press:\n${actions}`
  const said = /An action for several entities is one action for each of them now/
  const list = convert(
    press(
      '      # Both at once\n      - homeassistant.service:\n          service: light.turn_on\n          data:\n            brightness: 10\n            entity_id:\n              - light.hall\n              - light.stairs\n            transition: 2\n      - logger.log: done\n',
    ),
  )
  const one = (entity: string) =>
    `      - espnow2mqtt_device.call:\n          action: light.turn_on\n          entity_id: ${entity}\n          data:\n            brightness: 10\n            transition: 2\n`
  assert.ok(list.text.endsWith(`    on_press:\n      # Both at once\n${one('light.hall')}${one('light.stairs')}      - logger.log: done\n`), list.text)
  assert.deepEqual(list.todos, [])
  assert.match(list.changes.join(), said)

  const short = convert(press('      - homeassistant.action: {action: light.turn_off, data: {entity_id: "light.a, light.b", transition: 1}}\n'))
  assert.ok(
    short.text.endsWith(
      '      - espnow2mqtt_device.call: {action: light.turn_off, entity_id: light.a, data: {transition: 1}}\n' +
        '      - espnow2mqtt_device.call: {action: light.turn_off, entity_id: light.b, data: {transition: 1}}\n',
    ),
    short.text,
  )
  const three = convert(press('      - homeassistant.action:\n          action: light.toggle\n          data: {entity_id: [light.a, light.b, light.c]}\n'))
  assert.equal(three.text.match(/- espnow2mqtt_device\.call:\n          action: light\.toggle\n          entity_id: light\.[abc]\n/g)?.length, 3)

  // One entity is no reason to say it
  assert.doesNotMatch(convert(press('      - homeassistant.action:\n          action: light.toggle\n          data:\n            entity_id: light.a\n')).changes.join(), said)

  // Where no second action fits, or a name is no entity, it stays for the person
  for (const actions of [
    '      homeassistant.action:\n        action: light.toggle\n        data:\n          entity_id: light.a, light.b\n',
    '      - homeassistant.action:\n          action: light.toggle\n          data:\n            entity_id: light.a, all\n',
  ]) {
    const { text, todos: left } = convert(press(actions))
    assert.match(left.map((todo) => todo.text).join(), /The bridge takes one entity at a time/, actions)
    assert.ok(text.endsWith(actions), actions)
  }
})

test('what the device did when the network came or went, it does for the bridge', () => {
  const device = (text: string) => text.split('espnow2mqtt_device:\n')[1].split('\n\n')[0]
  const light = 'light:\n  - platform: status_led\n    id: led\n    pin: 2\n'
  // The lists of `wifi` and `api` become one, with the network first
  const both = convert(
    `${ESP}api:\n  on_client_connected:\n    - light.turn_on:\n        id: led\n        brightness: 50%\n  on_client_disconnected:\n    - if:\n        condition: wifi.connected\n        then:\n          - light.turn_off: led\n` +
      `wifi:\n  ssid: a\n  on_connect:\n    then:\n      - light.turn_on: led\n  on_disconnect:\n    - logger.log: "gone"\n${light}`,
  )
  assert.equal(
    device(both.text),
    '  on_connect:\n    - light.turn_on: led\n    - light.turn_on:\n        id: led\n        brightness: 50%\n' +
      '  on_disconnect:\n    - logger.log: "gone"\n    - if:\n        condition: espnow2mqtt_device.connected\n        then:\n          - light.turn_off: led',
  )
  assert.deepEqual(both.todos, [])
  assert.ok(both.changes.includes('What the device did when the network came or went, it does for the bridge now. It is under `on_connect` and `on_disconnect` of `espnow2mqtt_device`.'))
  // One action without a list moves as it is, next to the actions that Home Assistant can call
  const one = convert(`${ESP}${WIFI}  on_disconnect:\n    lambda: |-\n      id(led).turn_off();\napi:\n  services:\n    - service: go\n      then:\n        - light.toggle: led\n${light}`)
  assert.equal(device(one.text), '  actions:\n    - action: go\n      then:\n        - light.toggle: led\n  on_disconnect:\n    lambda: |-\n      id(led).turn_off();')
  // The bridge doesn't say who connected, and a list in brackets stays where it is
  const left = convert(
    `${ESP}${WIFI}api:\n  on_client_connected:\n    - if:\n        condition:\n          lambda: return client_info.find("Home") == 0;\n        then:\n          - light.turn_on: led\n  on_client_disconnected: [{light.turn_off: led}]\n${light}`,
  )
  assert.doesNotMatch(left.text, /on_connect|on_disconnect|client_info/)
  assert.match(left.todos[0].text, /^`api` had actions under `on_client_connected`, `on_client_disconnected`/)
  // Two that are no lists can't become one, and a config that has the section of the device keeps its own
  const two = convert(`${ESP}${WIFI}  on_connect:\n    lambda: id(led).turn_on();\napi:\n  on_client_connected:\n    lambda: id(led).turn_on();\n${light}`)
  assert.equal(two.todos.length, 2)
  const own = convert(`${ESP}${WIFI}  on_connect:\n    - light.turn_on: led\nespnow2mqtt_device:\n${light}`)
  assert.match(own.todos[0].text, /^`wifi` had actions under `on_connect`/)
})

test('a device that opens a door or belongs to an alarm gets a to-do for a pairing code', () => {
  const config = (more: string) => `${ESP}${WIFI}api:\n${more}`
  const code = /^(\d+): This device (can open a door|belongs to an alarm)\. On Wi-Fi, the password kept strangers out\. Here, give it a `pairing_code`/
  const lock = 'lock:\n  - platform: template\n    name: Front door\n    optimistic: true\n'
  const door = convert(config(lock))
  assert.match(todos(config(lock))[0], code)
  assert.equal(door.text.split('\n')[door.todos[0].line! - 1], '  - platform: template')
  assert.equal(door.todos[0].link?.page, 'pairing#code')
  const garage = (kind: string) => `cover:\n  - platform: template\n    name: Garage\n    device_class: ${kind}\n    optimistic: true\n`
  assert.match(todos(config(garage('garage')))[0], /can open a door/)
  assert.match(todos(config('alarm_control_panel:\n  platform: template\n  name: Alarm\n  codes: ["1234"]\n'))[0], /belongs to an alarm/)
  // A blind lets nobody in, and neither does what Home Assistant doesn't see
  assert.deepEqual(todos(config(garage('blind'))), [])
  assert.deepEqual(todos(config(lock.replace('name: Front door', 'id: front_door'))), [])
  // With a code, nothing is left
  const done = door.text.replace('espnow2mqtt_device:\n', 'espnow2mqtt_device:\n  pairing_code: "481516"\n')
  assert.deepEqual(todos(done), [])
})

test('a config with more entities than a device can have says so', () => {
  const relays = (count: number) => Array.from({ length: count }, (_, i) => `  - platform: gpio\n    pin: ${i}\n    name: Relay ${i}\n`).join('')
  // Without a name, or internal, an entity doesn't count. Nor does a name in an automation
  const others =
    'sensor:\n  - platform: dht\n    pin: 4\n    temperature:\n      name: Temperature\n    humidity:\n      id: humidity\n' +
    '  - platform: uptime\n    name: Uptime\n    internal: true\n' +
    'button:\n  - platform: template\n    name: Go\n    on_press:\n      - logger.log:\n          format: x\n          name: no entity\n'
  const config = (count: number) => `${ESP}${WIFI}api:\nswitch:\n${relays(count)}${others}`
  assert.deepEqual(convert(config(62)).todos, [])
  const many = convert(config(66))
  assert.deepEqual(
    many.todos.map((todo) => todo.text),
    ['This config has 68 entities for Home Assistant, and a device can have 64. Give `internal: true` to 4 that you don’t need there. A device that needs all of them has to stay on Wi-Fi.'],
  )
  assert.equal(many.todos[0].link?.page, 'esphome#options')
})

test('what used the second clock uses the first one', () => {
  const uses =
    'text_sensor:\n  - platform: template\n    name: Now\n    lambda: |-\n      auto t = id(sntp_time).now();\n      return id( sntp_time ).now().strftime("%H");\nsun:\n  time_id: sntp_time\n'
  const first = uses.replaceAll('sntp_time', 'ha_time').replace('id( ha_time )', 'id(ha_time)')
  const config = (time: string) => `${ESP}${WIFI}api:\n${time}${uses}`
  // The first clock has a name of its own
  const named = convert(config('time:\n  - platform: homeassistant\n    id: ha_time\n  - platform: sntp\n    id: sntp_time\n    timezone: Europe/Amsterdam\n'))
  assert.ok(named.text.endsWith(`time:\n  - platform: espnow2mqtt_device\n    timezone: Europe/Amsterdam\n    id: ha_time\n${first}`), named.text)
  assert.deepEqual(named.todos, [])
  // Without one it takes the name of the second, also for a third
  const nameless = convert(config('time:\n  - platform: homeassistant\n    timezone: Europe/Berlin\n  - platform: sntp\n    id: sntp_time\n    timezone: Europe/Amsterdam\n  - platform: sntp\n    id: other\n') + 'moon:\n  time_id: other\n')
  assert.ok(nameless.text.endsWith(`time:\n  - platform: espnow2mqtt_device\n    id: sntp_time\n    timezone: Europe/Berlin\n${uses}moon:\n  time_id: sntp_time\n`), nameless.text)
  assert.deepEqual(nameless.todos, [])
  const short = convert(config('time:\n  - {platform: homeassistant}\n  - {platform: sntp, id: sntp_time}\n'))
  assert.ok(short.text.endsWith(`time:\n  - {platform: espnow2mqtt_device, id: sntp_time}\n${uses}`), short.text)
  // A name that only reads like the clock stays
  const other = convert(config('time:\n  - platform: homeassistant\n    id: ha_time\n  - platform: sntp\n    id: sntp_time\n') + 'sensor:\n  - platform: template\n    name: sntp_time\n')
  assert.ok(other.text.endsWith('    name: sntp_time\n'), other.text)
})

test('the templates of an action stay, and Home Assistant fills them in', () => {
  const press = (action: string) => `${ESP}${WIFI}api:\nbutton:\n  - platform: template\n    name: B\n    on_press:\n${action}`
  const said = /Home Assistant still fills in the templates/
  const notify = '          data:\n            title: Air\n          data_template:\n            message: "It is {{ humidity | round(1) }} %"\n          variables:\n            humidity: return id(h).state;\n'
  const call = convert(press(`      - homeassistant.service:\n          service: notify.phone\n${notify}`))
  assert.ok(call.text.endsWith(`      - espnow2mqtt_device.call:\n          action: notify.phone\n${notify}`), call.text)
  assert.deepEqual(call.todos, [])
  assert.match(call.changes.join(), said)
  const event = convert(press(`      - homeassistant.event:\n          event: esphome.air\n${notify}`))
  assert.ok(event.text.endsWith(`      - espnow2mqtt_device.event:\n          event: esphome.air\n${notify}`), event.text)
  assert.match(event.changes.join(), said)
  // The entity goes to its own line, and the templates stay
  const light = convert(press('      - homeassistant.action:\n          action: light.turn_on\n          data:\n            entity_id: light.desk\n          data_template:\n            brightness: "{{ level }}"\n          variables:\n            level: return 100;\n'))
  assert.ok(light.text.endsWith('      - espnow2mqtt_device.call:\n          action: light.turn_on\n          entity_id: light.desk\n          data_template:\n            brightness: "{{ level }}"\n          variables:\n            level: return 100;\n'), light.text)
  assert.doesNotMatch(convert(press('      - homeassistant.action:\n          action: light.toggle\n          data:\n            entity_id: light.a\n')).changes.join(), said)

  for (const [templates, why] of [
    ['            message: "{{ states(\'sensor.outside\') }} °C"\n', /a template can use the variables, but it can’t read states of Home Assistant. Use `espnow2mqtt_device.call`. Read the state on the device with `platform: espnow2mqtt_device`, or a script/],
    ['            message: "{{ state_attr(\'climate.hall\', \'temperature\') }}"\n', /can’t read states/],
    ['            entity_id: "light.{{ room }}"\n', /a template can’t say what the action is for. Use `espnow2mqtt_device.call`. Give `entity_id` a value or a lambda/],
    ['            area_id: "{{ room }}"\n', /can’t say what the action is for/],
    ['            message:\n              - a\n', /`homeassistant.action`: Use `espnow2mqtt_device.call`\.$/],
  ] as const) {
    const action = `      - homeassistant.action:\n          action: notify.phone\n          data_template:\n${templates}`
    const { text, todos: left } = convert(press(action))
    assert.match(left.map((todo) => todo.text).join(), why, templates)
    assert.ok(text.endsWith(action), templates)
  }
})

test('an event in Home Assistant goes through the bridge', () => {
  const press = (event: string) => `${ESP}${WIFI}api:\nbinary_sensor:\n  - platform: gpio\n    pin: GPIO4\n    on_press:\n      - homeassistant.event:\n${event}`
  const fine = convert(press('          event: esphome.doorbell\n          data:\n            door: front\n            level: !lambda return 1;\n'))
  assert.match(fine.text, /      - espnow2mqtt_device\.event:\n          event: esphome\.doorbell\n          data:\n            door: front\n            level: !lambda return 1;\n/)
  assert.deepEqual(fine.todos, [])
  assert.equal(fine.asks, true)
  assert.match(fine.changes.join(), /Events in Home Assistant go through the bridge/)
  // A name that comes later is for ESPHome to check
  assert.deepEqual(todos(press('          event: esphome.${name}\n')), [])

  for (const [event, said] of [
    ['          event: esphome.doorbell\n          data_template:\n            x: "{{ states(\'sensor.x\') }}"\n', /`homeassistant.event`: Through the bridge, a template can use the variables, but it can’t read states of Home Assistant. Use `espnow2mqtt_device.event`/],
    ['          event: esphome.front-door\n', /only small letters, digits and `_` after `esphome.`/],
    ['          data:\n            door: front\n', /`homeassistant.event`: Use `espnow2mqtt_device.event`\.$/],
  ] as const) {
    const { text, todos: left } = convert(press(event))
    assert.match(text, /- homeassistant\.event:/, event)
    assert.equal(left.length, 1, event)
    assert.match(left[0].text, said, event)
    assert.equal(left[0].link?.page, 'device-actions#fire-an-event')
  }
})

test('levels for the log of the network', () => {
  const logger = 'logger:\n  logs:\n    mqtt.component: WARN\n    api.service: ERROR\n    http_request.arduino: NONE\n'
  assert.deepEqual(todos(`${ESP}${WIFI}${logger}`), [])
})

test('lines from Windows', () => {
  assert.equal(convert(`${ESP}${WIFI}`.replaceAll('\n', '\r\n')).text, convert(`${ESP}${WIFI}`).text)
})

test('what asked for the network asks for the bridge', () => {
  const { text, todos: left } = convert(`${ESP}
wifi:
  ssid: a
  on_connect:
    - logger.log: hello
api:
script:
  - id: ask
    then:
      - wait_until: api.connected
      - if:
          condition:
            and: [wifi.connected, {api.connected: {state_subscription_only: true}}]
          then:
            - logger.log: a
      - if:
          condition:
            not:
              - mqtt.connected:
              - api.connected:
                  state_subscription_only: true
          then:
            - lambda: |-
                if (global_api_server->is_connected()) return;
                if (wifi::global_wifi_component->is_connected()) return;
`)
  assert.match(text, /- wait_until: espnow2mqtt_device\.connected\n/)
  assert.match(text, /and: \[espnow2mqtt_device\.connected, \{espnow2mqtt_device\.connected: \{\}\}\]/)
  assert.match(text, / {14}- espnow2mqtt_device\.connected:\n {14}- espnow2mqtt_device\.connected:\n {10}then:/)
  assert.match(text, /\nespnow2mqtt_device:\n {2}on_connect:\n {4}- logger\.log: hello\n/)
  const code = left
  assert.deepEqual(
    code.map(({ line, text: todo }) => [text.split('\n')[line! - 1].trim(), /id\(bridge\)\.is_connected\(\)/.test(todo)]),
    [
      ['if (global_api_server->is_connected()) return;', true],
      ['if (wifi::global_wifi_component->is_connected()) return;', true],
    ],
  )
})
