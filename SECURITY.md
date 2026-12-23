# Security policy

## Report a vulnerability

Please don't describe a vulnerability in a public issue. Use [**Report a vulnerability**](https://github.com/shakogegia/espnow2mqtt/security/advisories/new) on the repo's **Security** tab, which only the maintainer can read. If that page isn't available, open an issue that only asks for a private contact, without any details.

Say which version you used, what an attacker needs, and what they can do. This is a spare-time project, so there is no promised response time.

## Versions

Only the latest release gets fixes. Before 1.0.0, a fix can require new firmware on the bridge and all devices.

## What to expect from it

- Nobody outside the project has reviewed the design yet. Don't use it for locks, alarms or anything that can hurt someone.
- The [design](docs/design.md) says what the encryption protects against and what it doesn't. Someone who can jam the radio can always stop messages.
- Pairing keys are in the flash of the bridge and of each device, without flash encryption. Someone who holds a device can read its key.
- The connection from the bridge to the MQTT broker isn't encrypted unless you set that up in ESPHome. Anyone with access to the broker can control the devices.
