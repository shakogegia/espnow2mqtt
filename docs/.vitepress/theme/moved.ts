// Sections that moved to another page. Links to the old place keep working. Never remove one.
const MOVED: Record<string, string> = {
  'boards#led-of-the-bridge': 'bridge#led-of-the-bridge',
  'boards#what-it-shows-by-itself': 'bridge#what-it-shows-by-itself',
  'boards#wake-pins': 'arduino#wake-pins',
  'devices#arduino': 'arduino',
  'devices#alarm-panels': 'types#alarm-panels',
  'devices#battery-level': 'battery#battery-level',
  'devices#cameras': 'types#cameras',
  'devices#dates-and-times': 'types#dates-and-times',
  'devices#esp8266': 'examples#esp8266',
  'devices#esphome': 'esphome',
  'devices#how-a-battery-device-works': 'battery',
  'devices#humidifiers': 'types#humidifiers',
  'devices#infrared': 'types#infrared',
  'devices#messages': 'types#messages',
  'devices#presence': 'types#presence',
  'devices#robots': 'types#robots',
  'devices#sirens': 'types#sirens',
  'devices#tags': 'types#tags',
  'devices#what-a-device-can-be': 'types',
  'devices#extend-the-range': 'range#use-a-relay',
  'flash#from-yaml': 'bridge#from-yaml',
  'flash#more-than-one-bridge': 'another-bridge',
  'flash#mqtt': 'start#mqtt',
  'flash#test-device': 'test-device',
  'flash#updates': 'bridge#updates',
  'home-assistant#backup-of-the-bridge': 'bridge#backup-of-the-bridge',
  'home-assistant#let-devices-run-actions-and-read-states': 'actions#let-devices-run-actions-and-read-states',
  'home-assistant#run-actions-with-the-blueprint': 'actions#run-actions-with-the-blueprint',
  'home-assistant#share-states-with-mqtt-statestream': 'actions#share-states-with-mqtt-statestream',
  'home-assistant#without-the-integration': 'actions#without-the-integration',
  'install#_2-add-a-first-device': 'esphome#first-device',
  'install#add-another-bridge': 'another-bridge',
  'install#back-up-the-bridge-s-keys': 'bridge#back-up-the-bridge-s-keys',
  'range#add-another-bridge': 'another-bridge',
  'usb#yaml': 'install#usb',
  'install#flash-the-bridge': 'install#wi-fi',
  'troubleshooting#a-device-doesn-t-pair': 'pairing#a-device-doesn-t-pair',
  'troubleshooting#pair-a-device-again': 'pairing#pair-a-device-again',
  'troubleshooting#replace-a-broken-bridge': 'bridge#replace-a-broken-bridge',
}

/** Where a link to an old section should go. `page` is the path below the site's base. */
export function movedTo(page: string, hash: string): string | undefined {
  const target = MOVED[page.replace(/\.html$/, '') + hash]
  return target && `/${target}`
}
