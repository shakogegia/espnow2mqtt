import { Document, LineCounter, isAlias, isCollection, isMap, isPair, isScalar, isSeq, parseDocument } from 'yaml'
import type { Node, Pair, Scalar, YAMLMap, YAMLSeq } from 'yaml'
import networkParts from './networkParts.json' with { type: 'json' }

// Changes an ESPHome config from Wi-Fi to the bridge, as docs/esphome.md says. It only cuts and adds text, and never
// writes the YAML anew, so comments, order, lambdas, !secret and !include stay as they are.
//
// What only the network needs is removed. What does something for the person has a to-do if there is no sure way to
// keep it. Inside automations and lambdas, such things stay in the text, so that ESPHome refuses them until the person
// has decided.

export interface Todo {
  /** In the new config. Without one, it is about something that is gone, or about the whole config. */
  line?: number
  text: string
  link?: Link
}
/** A trigger of a network section that moves to the device: as a whole, or as the actions of a list */
interface Carried {
  pair: MapPair
  to: string
  items?: Node[]
}
export interface Link {
  text: string
  /** A page of the docs */
  page: string
}
export interface Row {
  sign: ' ' | '-' | '+'
  text: string
}
export interface Result {
  /** Why there is no new config */
  problem?: Todo
  /** Why this device should rather stay on Wi-Fi */
  stay?: string
  text: string
  changes: string[]
  todos: Todo[]
  /** Home Assistant asks if the device may do what it does. */
  asks: boolean
}

type Kind = 'network' | 'update' | 'signal' | 'clock' | 'state' | 'control' | 'messages' | 'internet' | 'direct' | 'stay'
const PARTS = networkParts as Record<string, Kind>

const DEVICE = 'espnow2mqtt_device'
const SOURCE = 'github://shakogegia/espnow2mqtt'
const COMPONENT = [`- source: ${SOURCE}@stable`, '  refresh: 0s', `  components: [${DEVICE}]`]

// The kinds of entity that a device can have, and how many of them
const ENTITIES = [
  'sensor', 'binary_sensor', 'text_sensor', 'event', 'switch', 'number', 'select', 'button', 'light', 'cover',
  'valve', 'lock', 'fan', 'climate', 'text', 'datetime', 'water_heater', 'alarm_control_panel',
  'radio_frequency',
]
const MAX_ENTITIES = 64
// The kinds of cover that let someone in
const DOORS = /^(door|garage|gate)$/

// The sections that say when the network comes or goes, in the order in which that happens, and their triggers
const LINKS = ['wifi', 'ethernet', 'api', 'mqtt']
const LINK_TRIGGERS: Record<string, string> = {
  on_connect: 'on_connect',
  on_client_connected: 'on_connect',
  on_disconnect: 'on_disconnect',
  on_client_disconnected: 'on_disconnect',
}

const CHIPS = ['esp32', 'esp8266']
// `libretuya` is how older configs name `libretiny`
const OTHER_CHIPS = ['bk72xx', 'host', 'libretiny', 'libretuya', 'ln882x', 'nrf52', 'rp2', 'rp2040', 'rtl87xx']
const NO_WIFI = /esp32-?(h2|h4|h21|p4)/i

/** A package can have these too, and removing one that isn't there does no harm. */
const IN_PACKAGES = ['wifi', 'api', 'ota', 'captive_portal', 'web_server', 'improv_serial']

/** Options of an entity that ESPHome only takes together with `mqtt` or `web_server` */
const ENTITY_OPTIONS =
  /^(web_server|qos|retain|discovery|subscribe_qos|availability|command_retain|expire_after|([a-z_]+_)?(state|command)_topic)$/

const ENTITY_ID = /^[a-z0-9_]+\.[a-z0-9_]+$/
const TARGETS = ['device_id', 'area_id', 'floor_id', 'label_id', 'target']

const OPTIONS: Link = { text: 'Options', page: 'esphome#options' }
const ACTIONS: Link = { text: 'Actions with values', page: 'types#actions' }
const STATES: Link = { text: 'Read a state', page: 'device-actions#read-a-state' }
const CONTROL: Link = { text: 'Control an entity', page: 'device-actions#control-an-entity' }
/** What an entity of the platform `espnow2mqtt_device` can control in Home Assistant. A light is not among them. */
const CONTROLS: Record<string, string[]> = {
  button: ['button', 'input_button', 'scene', 'script'],
  number: ['input_number', 'number'],
  select: ['input_select', 'select'],
  switch: ['automation', 'fan', 'group', 'humidifier', 'input_boolean', 'light', 'remote', 'script', 'siren', 'switch'],
  text: ['input_text', 'text'],
}
const TEMPLATES = 'Home Assistant still fills in the templates of an action or an event, with the variables of the device.'
const EVENTS: Link = { text: 'Fire an event', page: 'device-actions#fire-an-event' }
const CODE: Link = { text: 'Use a pairing code', page: 'pairing#code' }
const DIRECT: Link = { text: 'Control without Home Assistant', page: 'direct-control' }

const LEFT_ACTIONS: [RegExp, string, Link?][] = [
  [/^mqtt\./, 'The device can’t send MQTT messages. A sensor or a text sensor with a name reaches Home Assistant by itself.', OPTIONS],
  [/^http_request\./, 'The device can’t reach the internet. Home Assistant can do it, and the device can ask for that with an action.', OPTIONS],
  [/^espnow\./, 'The bridge needs the radio for itself, so ESPHome’s own ESP-NOW can’t run next to it.', DIRECT],
  [/^udp\./, 'The device can’t send over the network.', DIRECT],
]
const NETWORK_ACTION =
  /^(api|bluetooth_proxy|espnow|ethernet|homeassistant|http_request|modem|mqtt|online_image|safe_mode|sendspin|udp|voice_assistant|wifi|wireguard)\.[a-z_.]+$/
/** Conditions that ask for the network, which ask for the bridge from now on */
const CONNECTED = /^(wifi|ethernet|api|mqtt)\.connected$/
const NETWORK_CODE = /\b(?:(?:\w+::)?global_(?:api_server|wifi_component|eth_component|mqtt_client)(?:->is_connected)?|(?:wifi|api|mqtt|network|ethernet|http_request|web_server|udp)::\w+|WiFi\.\w+|HTTPClient|WiFiClient)/g

type MapPair = Pair<Node, Node | null>
interface Edit {
  from: number
  to: number
  text: string
}
interface Entity {
  domain: string
  platform: string
  map: YAMLMap
  /** Removes it with its lines */
  remove: () => void
}

/** Returns the public key for updates that the ESP-NOW page puts behind the # of the address */
export function keyFrom(hash: string): string | undefined {
  const key = new URLSearchParams(hash.replace(/^#/, '').replaceAll('+', '%2B')).get('key') ?? ''
  return /^B[A-Za-z0-9+/]{86}=$/.test(key) ? key : undefined
}

export function convert(input: string, key?: string): Result {
  const source = input.replace(/\r\n?/g, '\n')
  const result: Result = { text: source, changes: [], todos: [], asks: false }
  const refuse = (text: string, line?: number, link?: Link): Result => ({ ...result, problem: { text, line, link } })

  const { doc, lineOf } = read(source)
  if (doc.errors.length) {
    const [error] = doc.errors
    return refuse(`Something is wrong with the YAML here or just above it: ${error.message.split(/ at line |; |:?\n/)[0]}.`, lineOf(error.pos[0]))
  }
  const root = doc.contents
  if (!isCollection(root) || (isSeq(root) && !root.items.some((item) => isMap(item) && item.has('platform')))) {
    return refuse('This is no ESPHome config. Paste the whole YAML of your device, from the first line to the last.')
  }
  const top = isMap(root) ? pairsOf(root) : []
  const find = (name: string) => top.find((pair) => keyOf(pair) === name)

  if (find('espnow2mqtt')) {
    return refuse('This is the config of a bridge. A bridge keeps its network, so there is nothing to change.')
  }
  const wrongChip = top.find((pair) => OTHER_CHIPS.includes(keyOf(pair)))
  if (wrongChip) {
    return refuse(
      `This device has a \`${keyOf(wrongChip)}\` chip. A device for the bridge needs an ESP32 with Wi-Fi or an ESP8266.`,
      lineOf(start(wrongChip.key)),
      { text: 'Supported boards', page: 'boards' },
    )
  }
  const esp32 = find('esp32')?.value
  const chip = isMap(esp32) && pairsOf(esp32).find((p) => /^(variant|board)$/.test(keyOf(p)) && NO_WIFI.test(textOf(p.value)))
  if (chip) {
    return refuse('This chip has no Wi-Fi radio, and ESP-NOW needs one.', lineOf(start(chip.key)), {
      text: 'Supported boards',
      page: 'boards',
    })
  }

  const edits: Edit[] = []
  const lost: Todo[] = []
  const removedIds = new Set<string>()
  const removedNodes = new Set<Node>()
  const change = (text: string) => {
    if (!result.changes.includes(text)) result.changes.push(text)
  }
  const drop = (pair: MapPair, parent: YAMLMap) => {
    edits.push(cutPair(source, pair, parent))
    if (pair.value) removedNodes.add(pair.value)
    idsIn(pair.value).forEach((id) => removedIds.add(id))
  }

  // A file that others include has no chip, and doesn't need the component itself.
  const packages = top.filter((pair) => keyOf(pair) === 'packages' || (keyOf(pair) === '<<' && tagOf(pair.value) === '!include'))
  const isPart = isSeq(root) || !(packages.length || ['esphome', ...CHIPS].some(find))
  const device = find(DEVICE)

  // The actions that Home Assistant can call move to the bridge's own section, if this page writes it
  const api = find('api')?.value
  const called = isMap(api) && !api.flow ? pairsOf(api).find((pair) => /^(actions|services)$/.test(keyOf(pair))) : undefined
  const moved = !device && !isPart && called && canMove(called.value) ? called : undefined

  // Sections

  const gone = top.filter((pair) => PARTS[keyOf(pair)] && !removes(pair.value))
  const only = (kind: Kind) => gone.map(keyOf).filter((name) => PARTS[name] === kind)
  if (only('network').length) change(`${sentence(only('network'))} gone, because the device has no Wi-Fi anymore.`)
  if (only('update').length) change(`${sentence(only('update'))} gone, because it waits for an update over Wi-Fi.`)
  // What a config does when the network comes or goes, it does for the bridge from now on, if this page writes its section
  const carried: Carried[] = []
  if (!device && !isPart) {
    for (const name of LINKS) {
      const section = gone.find((pair) => keyOf(pair) === name)?.value
      if (!isMap(section) || section.flow) continue
      for (const pair of pairsOf(section)) {
        const to = LINK_TRIGGERS[keyOf(pair)]
        // The API says who connected, and the bridge has no such thing
        if (!to || !pair.value || /\bclient_(info|address)\b/.test(rawOf(source, pair.value))) continue
        const value = pair.value
        const actions = isSeq(value) ? value : isMap(value) && value.items.length === 1 ? pairOf(value, 'then')?.value : undefined
        if (isSeq(actions) && !actions.flow && actions.items.length && actions.items.every((item) => isMap(item) || isScalar(item))) {
          carried.push({ pair, to, items: actions.items as Node[] })
        } else if (isMap(value) && !value.flow && value.items.length) {
          carried.push({ pair, to })
        }
      }
    }
    // Only lists of actions can become one list
    for (const to of ['on_connect', 'on_disconnect']) {
      const these = carried.filter((one) => one.to === to)
      if (these.length > 1 && these.some((one) => !one.items)) these.forEach((one) => carried.splice(carried.indexOf(one), 1))
    }
  }
  const stays = (pair: MapPair) => pair === moved || carried.some((one) => one.pair === pair)

  for (const pair of gone) {
    drop(pair, root as YAMLMap)
    describeSection(keyOf(pair), pair.value)
  }
  if (carried.length) {
    const names = [...new Set(carried.map((one) => one.to))].map((name) => `\`${name}\``).join(' and ')
    change(`What the device did when the network came or went, it does for the bridge now. It is under ${names} of \`${DEVICE}\`.`)
  }
  for (const section of gone) {
    // The rest of the section is gone, but these stay, so the page still changes what is inside them
    if (!isMap(section.value) || !pairsOf(section.value).some(stays)) continue
    removedNodes.delete(section.value)
    for (const pair of pairsOf(section.value)) if (!stays(pair) && pair.value) removedNodes.add(pair.value)
  }
  if (moved && isMap(api)) {
    idsIn(moved.value).forEach((id) => removedIds.delete(id))
    for (const pair of pairsOf(api)) if (pair !== moved) idsIn(pair.value).forEach((id) => removedIds.add(id))
  }

  function describeSection(name: string, value: Node | null) {
    const kind = PARTS[name]
    if (kind === 'stay') {
      stay(name)
    } else if (kind === 'internet') {
      change(`\`${name}\` is gone, because the device can’t reach the internet.`)
    } else if (kind === 'direct') {
      change(`\`${name}\` is gone, because the bridge needs the radio for itself.`)
      lost.push({ text: `With \`${name}\`, the device talked to other devices directly. The bridge has another way for that.`, link: DIRECT })
    } else if (kind === 'messages') {
      change(`\`${name}\` is gone. The bridge brings everything to Home Assistant.`)
    }
    if (!isMap(value)) return
    const services = pairsOf(value).find((pair) => /^(actions|services)$/.test(keyOf(pair)))
    if (name === 'api' && isSeq(services?.value)) {
      const names = services.value.items.flatMap((item) => (isMap(item) ? textAt(item, 'action') || textAt(item, 'service') || [] : []))
      const them = names.length > 1 ? 'them' : 'it'
      if (services === moved) {
        change(`Home Assistant can still call ${list(names)}. ${names.length > 1 ? 'They are' : 'It is'} under \`actions\` of \`${DEVICE}\` now.`)
        lost.push({ text: `In Home Assistant, ${list(names)} ${names.length > 1 ? 'have new names' : 'has a new name'}. Change the automations that use ${them}.`, link: ACTIONS })
      } else {
        lost.push({
          text: `Home Assistant could call ${list(names)} on this device. Put ${them} under \`actions\` of \`${DEVICE}\`, and change the automations that use ${them}. For a single value, a button, a number or a text with a name is easier.`,
          link: ACTIONS,
        })
      }
    }
    if (['ota', 'safe_mode'].includes(name)) return
    const triggers = pairsOf(value).filter((pair) => !stays(pair)).map(keyOf).filter((key) => key.startsWith('on_'))
    if (!triggers.length) return
    lost.push(
      name === 'mqtt' && triggers.some((trigger) => /message/.test(trigger))
        ? { text: `\`mqtt\` had actions under ${list(triggers)}, and they are gone too. For a state from Home Assistant, use \`watch\`.`, link: OPTIONS }
        : triggers.every((trigger) => /connect/.test(trigger))
          ? { text: `\`${name}\` had actions under ${list(triggers)}, and they are gone too. If the device still needs them, put them under \`on_connect\` or \`on_disconnect\` of \`${DEVICE}\`.`, link: OPTIONS }
          : { text: `\`${name}\` had actions under ${list(triggers)}, and they are gone too. If the device still needs them, put them under \`on_boot\` or another trigger.` },
    )
  }

  function stay(name: string) {
    change(`\`${name}\` is gone, because it needs a network.`)
    result.stay ??= `Better leave this device on Wi-Fi. It has \`${name}\`, which can’t work through the bridge, because ESP-NOW is only for short messages.`
  }

  // Entities and clocks

  const entities = isMap(root)
    ? top.filter((pair) => !gone.includes(pair)).flatMap((pair) => entitiesOf(pair, root))
    : entitiesOf(undefined, root as YAMLSeq)

  function entitiesOf(pair: MapPair | undefined, holder: YAMLMap | YAMLSeq): Entity[] {
    const domain = pair ? keyOf(pair) : ''
    const value = pair ? pair.value : holder
    const one = (map: YAMLMap, remove: () => void) => ({ domain, platform: textAt(map, 'platform'), map, remove })
    if (isMap(value) && value.has('platform')) return [one(value, () => drop(pair!, holder as YAMLMap))]
    if (!isSeq(value)) return []
    return value.items.flatMap((item) =>
      isMap(item)
        ? one(item, () => {
            removedNodes.add(item)
            idsIn(item).forEach((id) => removedIds.add(id))
          })
        : [],
    )
  }

  const kindOf = ({ domain, platform }: Entity): Kind | undefined =>
    domain ? PARTS[`${domain}.${platform}`] : /^(wifi_signal|wifi_info|status|safe_mode)$/.test(platform) ? 'signal' : undefined

  const left: Entity[] = []
  let clock: Entity | undefined
  // The id that the first clock gets from the second, if it has none of its own
  let clockId = ''
  let clockZone = false
  /** The ids of what is gone, with the id of what took its place */
  const renamed = new Map<string, string>()
  for (const entity of entities) {
    const kind = kindOf(entity)
    const { platform, map } = entity
    if (kind === 'clock') {
      if (!clock) {
        clock = entity
        useBridgeClock(map)
        left.push(entity)
        continue
      }
      // Two of them would both be the bridge's.
      entity.remove()
      change('The second clock is gone, because both would get their time from the bridge.')
      // What used it uses the first one from now on, in the same time zone
      const more: string[] = []
      const id = textAt(map, 'id')
      if (id) {
        removedIds.delete(id)
        const kept = textAt(clock.map, 'id') || clockId
        if (kept) renamed.set(id, kept)
        else {
          more.push(`id: ${id}`)
          clockId = id
        }
      }
      const zone = pairOf(map, 'timezone')
      if (zone && !clock.map.has('timezone') && !clockZone) {
        more.push(blockOf(source, zone))
        clockZone = true
      }
      if (more.length) insertAfter(pairOf(clock.map, 'platform')!, clock.map, more)
      if (map.has('on_time') || map.has('on_time_sync')) {
        lost.push({ text: `The clock \`${platform}\` had its own actions, and they are gone too. Put them under the first clock.` })
      }
    } else if (kind === 'state') {
      const problem = followState(entity)
      if (problem) lost.push(problem)
      left.push(entity)
    } else if (kind === 'signal') {
      entity.remove()
      change(
        platform === 'safe_mode'
          ? 'The restart in safe mode is gone, because it waits for an update over Wi-Fi.'
          : platform === 'wifi_signal'
            ? '`wifi_signal` is gone. In Home Assistant, the bridge gives each device the sensors “Signal strength”, “Packet loss” and “Last seen”.'
            : platform === 'status'
              ? '`status` is gone. In Home Assistant, the entities of a device are unavailable while it is away, and “Last seen” says since when.'
              : `\`${platform}\` is gone, because the device is in no network anymore.`,
      )
    } else if (kind === 'update') {
      entity.remove()
      change(`\`${platform}\` under \`${entity.domain}\` is gone, because it needs Wi-Fi.`)
    } else if (kind === 'control') {
      if (CONTROLS[entity.domain]) {
        const problem = controlThroughBridge(entity)
        if (problem) lost.push(problem)
        left.push(entity)
      } else {
        entity.remove()
        change(`${title(map)} is gone, because it controlled Home Assistant over Wi-Fi.`)
        lost.push({
          text: `${title(map)} controlled \`${textAt(map, 'entity_id')}\` in Home Assistant. A \`switch\` with the platform \`${DEVICE}\` turns it on and off, and the action \`${DEVICE}.call\` does the rest.`,
          link: CONTROL,
        })
      }
    } else if (kind === 'messages') {
      entity.remove()
      change(`${title(map)} is gone, because it needs \`mqtt\`.`)
      lost.push({
        text: `${title(map)} got its value from the MQTT topic \`${textAt(map, 'topic')}\`. If Home Assistant has the same value, use \`watch\`.`,
        link: OPTIONS,
      })
    } else if (kind === 'internet' || kind === 'direct') {
      entity.remove()
      change(`${title(map)} is gone, because \`${platform}\` needs a network.`)
      if (kind === 'direct') lost.push({ text: `${title(map)} got its value directly from another device. The bridge has another way for that.`, link: DIRECT })
    } else if (kind === 'stay') {
      entity.remove()
      stay(platform)
    } else {
      left.push(entity)
    }
  }

  // Copies of something that is gone, such as the Wi-Fi signal in percent
  for (let again = true; again; ) {
    again = false
    for (const entity of [...left]) {
      if (entity.platform !== 'copy' || !removedIds.has(textAt(entity.map, 'source_id'))) continue
      left.splice(left.indexOf(entity), 1)
      entity.remove()
      change(`${title(entity.map)} is gone, because it was a copy of \`${textAt(entity.map, 'source_id')}\`.`)
      again = true
    }
  }

  // The lines of the removed items of each list, or the whole section if nothing is left in it
  const lists = isMap(root) ? top.map((pair) => ({ pair, value: pair.value })) : [{ pair: undefined, value: root as Node }]
  for (const { pair, value } of lists) {
    if (!isSeq(value) || removedNodes.has(value)) continue
    const items = value.items.filter((item) => removedNodes.has(item as Node)) as Node[]
    if (!items.length) continue
    if (pair && items.length === value.items.length) edits.push(cutPair(source, pair, root as YAMLMap))
    else items.forEach((item) => edits.push(cutItem(source, item, value)))
  }

  function useBridgeClock(map: YAMLMap) {
    const platform = pairOf(map, 'platform')!
    replace(platform.value!, DEVICE)
    const servers = pairOf(map, 'servers')
    if (servers) edits.push(cutPair(source, servers, map))
    change(`The clock gets its time from the bridge, not from ${textOf(platform.value) === 'sntp' ? 'the internet' : 'Home Assistant'}.`)
  }

  /** Lets a `homeassistant` sensor get its state from the bridge. Returns why it can't. */
  function followState({ map }: Entity): Todo | undefined {
    const entity = pairOf(map, 'entity_id')
    const attribute = pairOf(map, 'attribute')
    const wanted = textOf(entity?.value)
    const problem = (why: string) => ({
      line: undefined,
      text: `${title(map)} still reads \`${wanted || 'a state'}\` over Wi-Fi. ${why}`,
      link: STATES,
    })
    if (!entity || !(ENTITY_ID.test(wanted) || wanted.includes('$'))) {
      return problem(`Give it the platform \`${DEVICE}\` and an \`entity_id\` such as \`light.desk\`.`)
    }
    const detail = textOf(attribute?.value)
    if (attribute && !(/^[a-z0-9_]+$/.test(detail) || detail.includes('$'))) {
      return problem(`The bridge can’t read the attribute \`${detail}\`, because its name has other characters than a-z, 0-9 and _.`)
    }
    replace(pairOf(map, 'platform')!.value!, DEVICE)
    change(`States from Home Assistant come through the bridge. Their sensors have the platform \`${DEVICE}\` now, and the rest of the config uses them as before.`)
    result.asks = true
  }

  /** Lets a `homeassistant` switch and the like run its action through the bridge. Returns what is left to do. */
  function controlThroughBridge({ domain, map }: Entity): Todo | undefined {
    const wanted = textAt(map, 'entity_id')
    const domains = CONTROLS[domain]
    const fits = wanted.includes('$') || (ENTITY_ID.test(wanted) && domains.includes(wanted.split('.')[0]))
    if (!fits) {
      return {
        line: undefined,
        text: `${title(map)} still controls \`${wanted || 'something'}\` over Wi-Fi. With the platform \`${DEVICE}\`, a \`${domain}\` takes ${list(domains)}. For anything else, use the action \`${DEVICE}.call\`.`,
        link: CONTROL,
      }
    }
    replace(pairOf(map, 'platform')!.value!, DEVICE)
    change(`What controlled Home Assistant over Wi-Fi does it through the bridge, with the platform \`${DEVICE}\`.`)
    result.asks = true
    if (domain !== 'select') return
    // ESPHome asked Home Assistant for the options, and these say how many it kept
    for (const name of ['max_options', 'options_buffer_size']) {
      const pair = pairOf(map, name)
      if (pair) edits.push(cutPair(source, pair, map))
    }
    return {
      line: undefined,
      text: `${title(map)} needs its \`options\` in the config, such as \`options: [Day, Night]\`. Use the ones that \`${wanted}\` has in Home Assistant.`,
      link: CONTROL,
    }
  }

  // Options that need `mqtt` or `web_server`

  const options = new Set<string>()
  for (const { map } of left) {
    walk(map, (node, key) => {
      if (key?.startsWith('on_') || key === 'then') return false
      if (!isMap(node)) return
      for (const pair of pairsOf(node)) {
        if (!ENTITY_OPTIONS.test(keyOf(pair))) continue
        edits.push(cutPair(source, pair, node))
        options.add(keyOf(pair))
      }
    })
  }
  if (options.size) change(`Under your entities, ${sentence([...options])} gone, because only \`mqtt\` or \`web_server\` uses that.`)

  // Actions

  /** Lets what named something that is gone name what took its place: as an id, and as `id(...)` in code */
  function rename(node: Scalar, key: string | undefined) {
    const text = node.value as string
    for (const [old, kept] of renamed) {
      if (text === old && !NO_ID.test(key ?? '')) replace(node, kept)
      const from = start(node)
      const raw = source.slice(from, end(source, node))
      for (const use of raw.matchAll(new RegExp(`\\bid\\(\\s*${escape(old)}\\s*\\)`, 'g'))) {
        edits.push({ from: from + use.index, to: from + use.index + use[0].length, text: `id(${kept})` })
      }
    }
  }

  const askBridge = (node: Node) => {
    replace(node, `${DEVICE}.connected`)
    change('Conditions that asked for the network ask if the bridge answers.')
  }
  walk(root, (node, key) => {
    if (removedNodes.has(node)) return false
    if (isScalar(node) && CONNECTED.test(textOf(node)) && !/name$/.test(key ?? '')) askBridge(node)
    if (isScalar(node) && typeof node.value === 'string') rename(node, key)
    if (!isMap(node)) return
    for (const pair of pairsOf(node)) {
      if (CONNECTED.test(keyOf(pair))) {
        askBridge(pair.key)
        // Its options are about the network too
        if (isMap(pair.value)) pairsOf(pair.value).forEach((option) => edits.push(cutPair(source, option, pair.value as YAMLMap)))
      } else if (keyOf(pair) === 'homeassistant.tag_scanned') {
        replace(pair.key, `${DEVICE}.tag_scanned`)
        change('The device tells the bridge about a scanned tag.')
      } else if (isCall(pair) && !whyNoCall(pair.value, isOnlyInItem(pair, node))) {
        convertCall(pair, pair.value as YAMLMap)
      } else if (isEvent(pair) && !whyNoEvent(pair.value)) {
        replace(pair.key, `${DEVICE}.event`)
        change('Events in Home Assistant go through the bridge. The automations that start from them stay as they are.')
        if (hasTemplates(pair.value as YAMLMap)) change(TEMPLATES)
        result.asks = true
      }
    }
  })

  /** True if an action is all that its item of a list has, so that more items can follow it */
  function isOnlyInItem(pair: MapPair, map: YAMLMap): boolean {
    const at = start(pair.key)
    return map.items.length === 1 && !map.flow && /^ *- +$/.test(source.slice(lineStart(source, at), at))
  }

  function convertCall(pair: MapPair, call: YAMLMap) {
    const first = edits.length
    replace(pair.key, `${DEVICE}.call`)
    const service = pairOf(call, 'service')
    if (service) replace(service.key, 'action')
    const data = pairOf(call, 'data')
    const target = isMap(data?.value) ? pairOf(data.value, 'entity_id') : undefined
    const several = entitiesOfCall(target?.value)
    if (target && isMap(data?.value)) {
      const only = data.value.items.length === 1
      // One of several entities takes this place later
      const lines = several ? `entity_id: ${ONE_ENTITY}` : blockOf(source, target)
      if (call.flow || data.value.flow) {
        const raw = several ? lines : `entity_id: ${rawOf(source, target.value!)}`
        if (only) edits.push({ from: start(data.key), to: end(source, data.value), text: raw })
        else {
          edits.push(cutPair(source, target, data.value))
          insertBefore(data, call, raw)
        }
      } else {
        const indent = columnOf(source, start(data.key))
        const moved = shift(lines, indent - columnOf(source, start(target.key)))
        if (only) edits.push({ from: start(data.key), to: end(source, data.value), text: moved })
        else {
          edits.push(cutPair(source, target, data.value))
          insertBefore(data, call, moved)
        }
      }
    }
    if (several) {
      // The item as it is now, once for each entity
      const from = start(pair.key)
      const to = lineEnd(source, pairEnd(source, pair))
      const inner = edits.splice(first).map((edit) => ({ ...edit, from: edit.from - from, to: edit.to - from }))
      const item = apply(source.slice(from, to), inner)
      const dash = `\n${' '.repeat(dashOf(source, pair.key))}- `
      edits.push({ from, to, text: several.map((entity) => item.replace(ONE_ENTITY, entity)).join(dash) })
    }
    change('Actions in Home Assistant run through the bridge.')
    if (hasTemplates(call)) change(TEMPLATES)
    if (several) change('An action for several entities is one action for each of them now, because the bridge takes one entity at a time.')
    result.asks = true
  }

  /** The lines of the actions of `api`, as they go under the device, with all that this page changed in them */
  function movedActions(pair: MapPair): string[] {
    replace(pair.key, 'actions')
    for (const item of (pair.value as YAMLSeq).items) {
      const service = pairOf(item as YAMLMap, 'service')
      if (service) replace(service.key, 'action')
    }
    return movedLines(start(pair.key), lineEnd(source, pairEnd(source, pair)), 2)
  }

  /** The lines of the triggers for the network, as they go under the device */
  function movedTriggers(): string[] {
    const lines: string[] = []
    for (const to of ['on_connect', 'on_disconnect']) {
      const these = carried.filter((one) => one.to === to)
      if (!these.length) continue
      if (!these[0].items) {
        const { pair } = these[0]
        replace(pair.key, to)
        lines.push(...movedLines(start(pair.key), lineEnd(source, pairEnd(source, pair)), 2))
        continue
      }
      lines.push(`  ${to}:`)
      for (const item of these.flatMap((one) => one.items!)) {
        const from = lineStart(source, start(item)) + dashOf(source, item)
        lines.push(...movedLines(from, lineEnd(source, end(source, item)), 4))
      }
    }
    return lines
  }

  /** A part of the config at another place, with all that this page changed in it */
  function movedLines(from: number, to: number, column: number): string[] {
    const inner = edits
      .filter((edit) => from <= edit.from && edit.to <= to)
      .map((edit) => ({ ...edit, from: edit.from - from, to: edit.to - from }))
    const text = shift(apply(source.slice(from, to), inner), column - columnOf(source, from))
    return text.split('\n').map((line, index) => (index ? line : ' '.repeat(column) + line))
  }

  function replace(node: Node, text: string) {
    edits.push({ from: start(node), to: end(source, node), text })
  }
  function insertAfter(pair: MapPair, map: YAMLMap, lines: string[]) {
    if (map.flow) {
      const at = end(source, pair.value!)
      edits.push({ from: at, to: at, text: lines.map((line) => `, ${line}`).join('') })
    } else {
      const at = lineEnd(source, end(source, pair.value!))
      const indent = ' '.repeat(columnOf(source, start(pair.key)))
      edits.push({ from: at, to: at, text: lines.map((line) => `\n${indent}${line}`).join('') })
    }
  }
  function insertBefore(pair: MapPair, map: YAMLMap, text: string) {
    const at = start(pair.key)
    edits.push({ from: at, to: at, text: map.flow ? `${text}, ` : `${text}\n${' '.repeat(columnOf(source, at))}` })
  }

  // The new sections

  const block: string[] = []
  const components = find('external_components')
  const hasSource = !!components?.value && source.slice(...rangeOf(source, components.value)).includes(DEVICE)
  if (!isPart && !hasSource) {
    if (!components) {
      block.push('external_components:', ...COMPONENT.map((line) => `  ${line}`), '')
    } else if (isSeq(components.value) && !components.value.flow && components.value.items.length) {
      const last = components.value.items.at(-1) as Node
      const at = lineEnd(source, end(source, last))
      const indent = ' '.repeat(dashOf(source, last))
      edits.push({ from: at, to: at, text: COMPONENT.map((line) => `\n${indent}${line}`).join('') })
    } else {
      lost.push({ text: `Add \`{source: ${SOURCE}@stable, refresh: 0s, components: [${DEVICE}]}\` to your \`external_components\`.`, link: { text: 'Change the config', page: 'esphome#change' } })
    }
    result.changes.unshift(`\`${DEVICE}\` is new. It connects the device to the bridge.`)
  }
  if (!device && !isPart) {
    // An ESP8266 can't go back to its old firmware, so its owner has to decide that
    const updates = key && !isPart && find('esp32') ? ['  updates:', `    public_key: "${key}"`] : []
    if (updates.length) change('`updates` is new. With the key of your Home Assistant, new versions come over ESP-NOW and need no cable.')
    block.push(`${DEVICE}:`, ...updates, ...(moved ? movedActions(moved) : []), ...movedTriggers(), '')
  }
  if (packages.length) {
    const own = top.filter((pair) => !PARTS[keyOf(pair)] || removes(pair.value)).map(keyOf)
    const lines = IN_PACKAGES.filter((name) => !own.includes(name)).map((name) => `${name}: !remove`)
    if (lines.length) {
      block.push('# If a package has these, they go away for this device only', ...lines, '')
      change('Lines with `!remove` take the network out of your packages. The packages themselves stay as they are, so your other devices can still use them.')
    }
  }
  if (block.length) {
    // In place of the first section that goes away, which is usually `wifi`
    const chipPair = CHIPS.map(find).find(Boolean) ?? find('esphome') ?? top.at(-1)!
    const at = gone.length
      ? cutPair(source, gone[0], root as YAMLMap).from
      : Math.min(source.length, lineEnd(source, rangeWithComments(source, chipPair)[1]) + 1)
    const before = source.slice(0, at)
    const lead = !before || before.endsWith('\n\n') ? '' : before.endsWith('\n') ? '\n' : '\n\n'
    edits.unshift({ from: at, to: at, text: `${lead}${block.join('\n')}\n` })
  }

  result.text = tidy(apply(source, edits), source)

  // What is left. The lines are those of the new config, so this reads it again.

  const after = read(result.text)
  if (after.doc.errors.length || !after.doc.contents) {
    return refuse(
      'This config is written in a way that this page can’t change safely. Change it by hand.',
      undefined,
      { text: 'Change the config', page: 'esphome#change' },
    )
  }
  const count = isMap(after.doc.contents) ? entityCount(after.doc.contents) : 0
  if (count > MAX_ENTITIES) {
    lost.push({
      text: `This config has ${count} entities for Home Assistant, and a device can have ${MAX_ENTITIES}. Give \`internal: true\` to ${count - MAX_ENTITIES} that you don’t need there. A device that needs all of them has to stay on Wi-Fi.`,
      link: OPTIONS,
    })
  }
  if (isMap(after.doc.contents)) lost.push(...codeTodo(after.doc.contents, after.lineOf))
  result.todos = [
    ...lost,
    ...packageTodos(after.doc.contents, after.lineOf),
    ...leftovers(result.text, after.doc.contents, after.lineOf, removedIds, isPart),
  ]
  if (isPart && result.changes.length) {
    result.todos.push({ text: 'This is only a part of a config. Change the file that includes it too. If a device on Wi-Fi also uses this part, work on a copy of it.' })
  }
  return result
}

/** The to-do for a device that opens a door or belongs to an alarm: on Wi-Fi the password kept strangers out, here a pairing code does */
function codeTodo(root: YAMLMap, lineOf: (at: number) => number): Todo[] {
  const device = pairOf(root, DEVICE)?.value
  if (isMap(device) && device.has('pairing_code')) return []
  const shown = (pair: MapPair | undefined) =>
    (isSeq(pair?.value) ? pair.value.items : [pair?.value]).filter(
      (item): item is YAMLMap => isMap(item) && !!textAt(item, 'name') && textAt(item, 'internal') !== 'true',
    )
  const door = shown(pairOf(root, 'lock'))[0] ?? shown(pairOf(root, 'cover')).find((cover) => DOORS.test(textAt(cover, 'device_class')))
  const alarm = shown(pairOf(root, 'alarm_control_panel'))[0]
  const entity = door ?? alarm
  if (!entity) return []
  const what = door ? 'can open a door' : 'belongs to an alarm'
  return [
    {
      line: lineOf(start(entity)),
      text: `This device ${what}. On Wi-Fi, the password kept strangers out. Here, give it a \`pairing_code\`, so that only a bridge with the same code can pair with it.`,
      link: CODE,
    },
  ]
}

/** How many entities Home Assistant gets: all that have a name and are not internal, as the device counts them */
function entityCount(root: YAMLMap): number {
  let count = 0
  for (const pair of pairsOf(root)) {
    if (!ENTITIES.includes(keyOf(pair))) continue
    walk(pair.value as Node, (node, key) => {
      if (key && /^(on_.*|then|filters|effects|lambda|.*_action)$/.test(key)) return false
      if (isMap(node) && textAt(node, 'name') && textAt(node, 'internal') !== 'true') count++
    })
  }
  return count
}

/** The to-dos for files that this page can't see */
function packageTodos(root: Node, lineOf: (at: number) => number): Todo[] {
  const todos: Todo[] = []
  let packaged = false
  walk(root, (node, key, path) => {
    if (path[0] === 'packages' && isScalar(node) && path.length) packaged = true
    if (path[0] === 'packages' || tagOf(node) !== '!include') return
    if (key === '<<' && path.length === 1) {
      todos.push({
        line: lineOf(start(node)),
        text: 'This page can’t see the file that you include here. Use `packages:` for it in place of `<<:`, because `!remove` works better with that.',
      })
      packaged = true
      return
    }
    const file = isScalar(node) ? textOf(node) : isMap(node) ? textAt(node, 'file') : ''
    todos.push({ line: lineOf(start(node)), text: `This page can’t see the file \`${file}\`. Paste it here as well, and change it in the same way.` })
  })
  if (packaged) {
    todos.push({
      text: 'This page can’t see what is in your packages. If ESPHome still names a section that needs Wi-Fi, add it with `!remove`, such as `mqtt: !remove`. A sensor in a package goes away with `- id: !remove its_id`.',
    })
  }
  return todos
}

/** The to-dos for what still needs a network in automations and lambdas, and for what uses something that is gone */
function leftovers(source: string, root: Node, lineOf: (at: number) => number, removedIds: Set<string>, isPart: boolean): Todo[] {
  const todos: Todo[] = []
  const declared = new Set(idsIn(root))
  const ids = [...removedIds].filter((id) => !declared.has(id))
  const add = (node: Node, text: string, link?: Link, part = '') => {
    // Code can have many lines, so this looks for the one that matters.
    const inside = part ? rawOf(source, node).indexOf(part) : 0
    const line = lineOf(start(node) + Math.max(0, inside))
    if (!todos.some((todo) => todo.line === line && todo.text === text)) todos.push({ line, text, link })
  }
  const action = (node: Node, name: string) => {
    if (!NETWORK_ACTION.test(name)) return
    const [, text, link] = LEFT_ACTIONS.find(([pattern]) => pattern.test(name)) ?? [0, 'It needs a network. Remove it or do it in another way.']
    add(node, `\`${name}\`: ${text}`, link)
  }
  walk(root, (node, key, path) => {
    // The level of `mqtt.component` in the log does no harm without MQTT
    if (path.join('.') === 'logger.logs') return false
    if (isMap(node)) {
      for (const pair of pairsOf(node)) {
        if (isCall(pair)) add(pair.key, `\`${keyOf(pair)}\`: ${whyNoCall(pair.value)}`, OPTIONS)
        else if (isEvent(pair)) add(pair.key, `\`${keyOf(pair)}\`: ${whyNoEvent(pair.value)}`, EVENTS)
        else action(pair.key, keyOf(pair))
      }
    }
    if (!isScalar(node) || typeof node.value !== 'string') return
    const text = node.value
    action(node, text)
    if (key === 'platform' && isPart && text === 'homeassistant') {
      add(node, 'This reads something from Home Assistant over Wi-Fi. Paste it together with its section, such as `sensor:`, and this page can change it.')
    }
    if (!/^(name|friendly_name|comment|ssid)$/.test(key ?? '')) {
      for (const [code] of text.matchAll(NETWORK_CODE)) {
        const instead = code.endsWith('is_connected')
          ? `Remove that part, or give \`${DEVICE}\` an \`id\` such as \`bridge\` and use \`id(bridge).is_connected()\`.`
          : 'Remove that part.'
        add(node, `The code uses \`${code}\`, which needs a network. ${instead}`, undefined, code)
      }
    }
    for (const id of ids) {
      const inCode = new RegExp(`\\bid\\(\\s*${escape(id)}\\s*\\)`).exec(text)?.[0]
      const asId = text === id && !NO_ID.test(key ?? '')
      if (inCode || asId) add(node, `This still uses \`${id}\`, which is gone. Remove this part, or give it another value.`, undefined, inCode)
    }
  })
  return todos
}

/** Keys with a text of their own, which is no id even if it reads like one */
const NO_ID = /^(name|friendly_name|comment|platform|icon|entity_id|text|format)$/

const ACTION_NAME = /^(?!e2m_)[a-z0-9_]{1,32}$/
const VALUE_NAME = /^[A-Za-z0-9_]+$/
const VALUE_TYPES = ['bool', 'int', 'float', 'string']
const MAX_VALUES = 16

/** If the actions of `api` can go under the device as they are: names and types that it takes, and nothing that answers */
function canMove(actions: Node | null): boolean {
  if (!isSeq(actions) || actions.flow || !actions.items.length) return false
  const names = new Set<string>()
  return actions.items.every((item) => {
    if (!isMap(item) || !pairsOf(item).every((pair) => /^(action|service|variables|then)$/.test(keyOf(pair)))) return false
    const name = textAt(item, 'action') || textAt(item, 'service')
    if (!ACTION_NAME.test(name) || names.has(name) || !item.has('then')) return false
    names.add(name)
    const variables = pairOf(item, 'variables')?.value
    if (isEmpty(variables)) return true
    return (
      isMap(variables) &&
      variables.items.length <= MAX_VALUES &&
      pairsOf(variables).every((pair) => VALUE_NAME.test(keyOf(pair)) && VALUE_TYPES.includes(textOf(pair.value)))
    )
  })
}

const isCall = (pair: MapPair) => /^homeassistant\.(action|service)$/.test(keyOf(pair))

/** Stands for one of the entities of an action, until the action is written once for each */
const ONE_ENTITY = '\u0000entity\u0000'

/** The entities of an action that names several, as `light.a, light.b` or as a list */
function entitiesOfCall(node: Node | null | undefined): string[] | undefined {
  const names = isSeq(node)
    ? node.items.map((item) => (isScalar(item) ? textOf(item) : ''))
    : isScalar(node) && !tagOf(node) && /,/.test(textOf(node))
      ? textOf(node).split(',').map((name) => name.trim())
      : []
  return names.length > 1 && names.every((name) => ENTITY_ID.test(name)) ? names : undefined
}

/** Says why an action in Home Assistant can't run through the bridge as it is. */
function whyNoCall(call: Node | null, canRepeat = false): string | undefined {
  const by = `Use \`${DEVICE}.call\`.`
  if (!isMap(call)) return by
  const keys = pairsOf(call).map(keyOf)
  if (keys.some((key) => /^(capture_response|response_template|on_success|on_error)$/.test(key))) {
    return `The device gets no answer from an action. ${by} Use \`watch\` to see what happened.`
  }
  if (keys.some((key) => !/^(action|service|data|data_template|variables)$/.test(key))) return by
  const templates = whyNoTemplates(call, by, 'a script in Home Assistant with the template in it')
  if (templates) return templates
  const action = pairOf(call, 'action') ?? pairOf(call, 'service')
  if (!isDotted(action?.value)) return by
  const data = pairOf(call, 'data')
  if (!data || isEmpty(data.value)) return
  if (!isMap(data.value)) return by
  const names = pairsOf(data.value).map(keyOf)
  if (names.some((name) => TARGETS.includes(name))) return `The bridge takes one entity, and no areas, labels or devices. ${by}`
  const entity = pairOf(data.value, 'entity_id')
  if (entity && !isDotted(entity.value) && !(canRepeat && entitiesOfCall(entity.value))) {
    return `The bridge takes one entity at a time. ${by} Do it once for each entity.`
  }
}

/** What a template can’t use through the bridge, because it reads from Home Assistant */
const READS_STATES = /\b(states|state_attr|is_state|is_state_attr|has_value|expand)\b/

const hasTemplates = (action: YAMLMap) => isMap(pairOf(action, 'data_template')?.value)

/** Says why the templates of an action or an event can’t stay as they are. Home Assistant still fills them in. */
function whyNoTemplates(action: YAMLMap, by: string, other: string): string | undefined {
  const templates = pairOf(action, 'data_template')
  const variables = pairOf(action, 'variables')
  if (variables && !isEmpty(variables.value) && !isMap(variables.value)) return by
  if (!templates || isEmpty(templates.value)) return
  if (!isMap(templates.value)) return by
  const pairs = pairsOf(templates.value)
  if (pairs.some((pair) => !isScalar(pair.value))) return by
  if (pairs.some((pair) => TARGETS.includes(keyOf(pair)) || keyOf(pair) === 'entity_id')) {
    return `Through the bridge, a template can’t say what the action is for. ${by} Give \`entity_id\` a value or a lambda.`
  }
  if (pairs.some((pair) => tagOf(pair.value) !== '!lambda' && READS_STATES.test(textOf(pair.value as Scalar)))) {
    return `Through the bridge, a template can use the variables, but it can’t read states of Home Assistant. ${by} Read the state on the device with \`platform: espnow2mqtt_device\`, or ${other}.`
  }
}

const isEvent = (pair: MapPair) => keyOf(pair) === 'homeassistant.event'
const EVENT_NAME = /^esphome\.[a-z0-9_]+$/

/** Says why an event can't go through the bridge as it is. */
function whyNoEvent(event: Node | null): string | undefined {
  const by = `Use \`${DEVICE}.event\`.`
  if (!isMap(event)) return by
  const keys = pairsOf(event).map(keyOf)
  if (keys.some((key) => !/^(event|data|data_template|variables)$/.test(key))) return by
  const templates = whyNoTemplates(event, by, 'let the automation in Home Assistant work it out')
  if (templates) return templates
  const name = pairOf(event, 'event')?.value
  if (!isScalar(name)) return by
  // A lambda or a substitution has its name only later
  const known = tagOf(name) !== '!lambda' && !/\$/.test(textOf(name))
  if (known && !EVENT_NAME.test(textOf(name))) {
    return `Through the bridge, the name of an event has only small letters, digits and \`_\` after \`esphome.\`. ${by} Give it such a name, and change the automations that start from it.`
  }
  const data = pairOf(event, 'data')
  if (data && !isEmpty(data.value) && !isMap(data.value)) return by
}

/** True for `light.desk`, a lambda or something with a substitution */
function isDotted(node: Node | null | undefined): boolean {
  return isScalar(node) && (tagOf(node) === '!lambda' || ENTITY_ID.test(textOf(node)) || (/\$/.test(textOf(node)) && !/[,\s]/.test(textOf(node))))
}

// Reading

function read(source: string) {
  const lines = new LineCounter()
  const doc = parseDocument(source, { lineCounter: lines, uniqueKeys: false, logLevel: 'error', prettyErrors: true }) as Document<Node>
  // The parser counts a tag or an anchor as something in front of the value. Here it is a part of it.
  if (doc.contents) {
    walk(doc.contents, (node) => {
      if (!node.range || isAlias(node) || !(node.tag || node.anchor)) return
      const [from, ...ends] = node.range
      const props = /(?:^|[\s,[{])((?:[!&][^\s,[\]{}]*\s*)+)$/.exec(source.slice(Math.max(0, from - 200), from))
      if (props) node.range = [from - props[1].length, ...ends]
    })
  }
  return { doc, lineOf: (at: number) => lines.linePos(at).line }
}

const pairsOf = (map: YAMLMap) => map.items as MapPair[]
const textOf = (node: Node | null | undefined) => (isScalar(node) && node.value !== null ? String(node.value) : '')
const keyOf = (pair: MapPair) => textOf(pair.key)
const pairOf = (map: YAMLMap, name: string) => pairsOf(map).find((pair) => keyOf(pair) === name)
const textAt = (map: YAMLMap, name: string) => textOf(pairOf(map, name)?.value)
const tagOf = (node: Node | null | undefined) => (node && !isAlias(node) ? (node as Scalar).tag : undefined)
const removes = (node: Node | null) => tagOf(node) === '!remove'
const isEmpty = (node: Node | null | undefined) => !node || (isScalar(node) && node.value === null && !tagOf(node))
const sentence = (names: string[]) =>
  names.length > 1 ? `${list(names.slice(0, -1))} and ${list(names.slice(-1))} are` : `${list(names)} is`
const list = (names: string[]) => names.map((name) => `\`${name}\``).join(', ') || 'something'
const escape = (text: string) => text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')

function title(map: YAMLMap): string {
  const name = textAt(map, 'name') || textAt(map, 'id')
  return name ? `“${name}”` : `The \`${textAt(map, 'platform')}\` entity`
}

/** Calls back for every value, with its key and the keys above it. `false` skips what is inside. */
function walk(root: Node, visit: (node: Node, key: string | undefined, path: string[]) => boolean | void) {
  const step = (node: Node | null, key: string | undefined, path: string[]) => {
    if (!node || visit(node, key, path) === false) return
    if (isMap(node)) for (const pair of pairsOf(node)) step(pair.value, keyOf(pair), [...path, keyOf(pair)])
    if (isSeq(node)) for (const item of node.items) step(isPair(item) ? null : (item as Node), key, path)
  }
  step(root, undefined, [])
}

/** The ids that a part of the config declares, and not those that its automations use */
function idsIn(root: Node | null): string[] {
  const ids: string[] = []
  if (root) {
    walk(root, (node, key) => {
      if (key && /^(on_.*|then|filters|lambda|.*_action)$/.test(key)) return false
      if (key === 'id' && isScalar(node) && textOf(node)) ids.push(textOf(node))
    })
  }
  return ids
}

// Text

/** Where a value starts, with its tag or anchor */
function start(node: Node): number {
  return node.range![0]
}

/** Where a value ends, without the space, comments and lines after it */
function end(source: string, node: Node): number {
  let [from, to] = node.range!
  while (to > from && /\s/.test(source[to - 1])) to--
  return to
}

const rangeOf = (source: string, node: Node): [number, number] => [start(node), end(source, node)]
const lineStart = (source: string, at: number) => source.lastIndexOf('\n', at - 1) + 1
const lineEnd = (source: string, at: number) => (source.indexOf('\n', at) < 0 ? source.length : source.indexOf('\n', at))
const columnOf = (source: string, at: number) => at - lineStart(source, at)
/** The column of the dash in front of a list item */
const dashOf = (source: string, item: Node) => source.lastIndexOf('-', start(item) - 1) - lineStart(source, start(item))

const rawOf = (source: string, node: Node) => source.slice(...rangeOf(source, node))

const pairEnd = (source: string, pair: MapPair) => end(source, isEmpty(pair.value) ? pair.key : pair.value!)

/** A pair of a block, from its key to the end of its last line */
function blockOf(source: string, pair: MapPair): string {
  return source.slice(start(pair.key), lineEnd(source, pairEnd(source, pair)))
}

/** Moves all lines but the first, which has no indent here */
function shift(text: string, columns: number): string {
  const [first, ...rest] = text.split('\n')
  const cut = new RegExp(`^ {0,${Math.max(0, -columns)}}`)
  return [first, ...rest.map((line) => (line.trim() ? ' '.repeat(Math.max(0, columns)) + line.replace(cut, '') : line))].join('\n')
}

/** The lines of a block, with the comment right above it and the comments inside at its end */
function linesOf(source: string, from: number, to: number, column: number): [number, number] {
  let first = lineStart(source, from)
  while (first > 0) {
    const above = lineStart(source, first - 1)
    const line = source.slice(above, first - 1)
    if (!/^\s*#/.test(line) || line.search(/\S/) !== column) break
    first = above
  }
  let last = lineEnd(source, to)
  for (let at = last; at < source.length; ) {
    const next = lineEnd(source, at + 1)
    const line = source.slice(at + 1, next)
    if (/^\s*#/.test(line) && line.search(/\S/) > column) last = next
    else if (line.trim()) break
    at = next
  }
  return [first, last]
}

const rangeWithComments = (source: string, pair: MapPair) =>
  linesOf(source, start(pair.key), pairEnd(source, pair), columnOf(source, start(pair.key)))

function cutLines(source: string, from: number, to: number, column: number, isFirst = false): Edit {
  const [first, last] = linesOf(source, from, to, column)
  let next = Math.min(source.length, last + 1)
  // One empty line stays between the lines above and below.
  const above = source.slice(0, first)
  if (isFirst || !above.trim() || /\n[ \t]*\n$/.test(above)) next += /^(?:[ \t]*\n)*/.exec(source.slice(next))![0].length
  return { from: first, to: next, text: '' }
}

function cutItem(source: string, item: Node, list: YAMLSeq): Edit {
  if (list.flow) return cutFlow(source, list.items as Node[], item, (node) => rangeOf(source, node))
  const dash = dashOf(source, item)
  return cutLines(source, lineStart(source, start(item)) + dash, end(source, item), dash, list.items[0] === item)
}

function cutPair(source: string, pair: MapPair, map: YAMLMap): Edit {
  if (map.flow) return cutFlow(source, pairsOf(map), pair, (other) => [start(other.key), pairEnd(source, other)])
  const from = start(pair.key)
  const column = columnOf(source, from)
  const next = pairsOf(map)[pairsOf(map).indexOf(pair) + 1]
  // The first one of a list item is on the line of the dash.
  if (next && source.slice(lineStart(source, from), from).trim()) return { from, to: start(next.key), text: '' }
  return cutLines(source, from, pairEnd(source, pair), column)
}

function cutFlow<T>(source: string, items: T[], item: T, range: (item: T) => [number, number]): Edit {
  const index = items.indexOf(item)
  const [from, to] = range(item)
  if (index + 1 < items.length) return { from, to: range(items[index + 1])[0], text: '' }
  return { from: index ? range(items[index - 1])[1] : from, to, text: '' }
}

function apply(source: string, edits: Edit[]): string {
  // What is inside a part that goes away needs no edit of its own.
  const size = (edit: Edit) => edit.to - edit.from
  const inside = (edit: Edit, cut: Edit) =>
    size(cut) > size(edit) &&
    (size(edit) ? cut.from <= edit.from && edit.to <= cut.to : cut.from < edit.from && edit.from < cut.to)
  const needed = edits.filter((edit) => !edits.some((cut) => inside(edit, cut)))
  let text = ''
  let at = 0
  for (const edit of needed.sort((a, b) => a.from - b.from || a.to - b.to)) {
    if (edit.to <= at && edit.from < at) continue
    if (edit.from < at) {
      // The last ones of a {short, form} go together, and the comma in front of them too
      text = text.replace(/,\s*$/, '')
      // The first ones of a list item are on the line of the dash, and what follows them goes there
      const isBehindDash = /- +$/.test(text) && source[edit.to - 1] === '\n'
      at = edit.to + (isBehindDash ? /^ */.exec(source.slice(edit.to))![0].length : 0)
      continue
    }
    text += source.slice(at, edit.from) + edit.text
    at = edit.to
  }
  return text + source.slice(at)
}

/** Ends the text as the original did */
function tidy(text: string, source: string): string {
  const ending = /\n*$/.exec(source)![0]
  return text.replace(/\s*$/, '') + ending
}

/** Compares the two configs line by line. */
export function compare(before: string, after: string): Row[] {
  const a = before.replace(/\r\n?/g, '\n').replace(/\n$/, '').split('\n')
  const b = after.replace(/\n$/, '').split('\n')
  let first = 0
  while (first < a.length && first < b.length && a[first] === b[first]) first++
  let same = 0
  while (same < a.length - first && same < b.length - first && a[a.length - 1 - same] === b[b.length - 1 - same]) same++
  const x = a.slice(first, a.length - same)
  const y = b.slice(first, b.length - same)
  // The length of the longest common part from each place on
  const width = y.length + 1
  const common = new Uint32Array((x.length + 1) * width)
  for (let i = x.length - 1; i >= 0; i--) {
    for (let j = y.length - 1; j >= 0; j--) {
      common[i * width + j] =
        x[i] === y[j] ? common[(i + 1) * width + j + 1] + 1 : Math.max(common[(i + 1) * width + j], common[i * width + j + 1])
    }
  }
  const rows: Row[] = a.slice(0, first).map((text) => ({ sign: ' ', text }))
  let i = 0
  let j = 0
  while (i < x.length || j < y.length) {
    if (i < x.length && j < y.length && x[i] === y[j]) {
      rows.push({ sign: ' ', text: x[i++] })
      j++
    } else if (j >= y.length || (i < x.length && common[(i + 1) * width + j] >= common[i * width + j + 1])) {
      rows.push({ sign: '-', text: x[i++] })
    } else {
      rows.push({ sign: '+', text: y[j++] })
    }
  }
  return [...rows, ...a.slice(a.length - same).map((text): Row => ({ sign: ' ', text }))]
}
