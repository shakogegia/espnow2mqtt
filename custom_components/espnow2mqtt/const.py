"""Names that the integration shares with the bridge."""

from typing import Final

from homeassistant.util.hass_dict import HassKey

DOMAIN: Final = "espnow2mqtt"
DOCS: Final = "https://shakogegia.github.io/espnow2mqtt"
# The ESP-NOW page, as a link inside Home Assistant
PAGE: Final = f"homeassistant://{DOMAIN}"

# The bridge doesn't follow the discovery prefix in Home Assistant's MQTT options
DISCOVERY_TOPIC: Final = "homeassistant/device/{}/config"

# The newest version that has something new for devices. The page offers no other one for them.
# tools/version.py sets it.
DEVICE_VERSION: Final = "0.44.0"

# The library adds these to every device, and the page shows them in its own way
LIBRARY_KEY_PREFIX = "e2m_"

# As in lib/espnow2mqtt/src/espnow2mqtt, in bridge.h and pairing.h
PERMIT_JOIN_SECONDS: Final = 120
MAX_PAIRING_CODE: Final = 32

# The option to show problems in Home Assistant's repairs, which is on at first
CONF_REPORT_PROBLEMS: Final = "report_problems"

# Something that the page shows has changed
SIGNAL_CHANGED: Final = f"{DOMAIN}_changed"

# Who has the page open
WATCHERS: HassKey[set[object]] = HassKey(f"{DOMAIN}_watchers")

# A bridge on a USB cable, below the config entry
SUBENTRY_USB_BRIDGE: Final = "usb_bridge"
# ESPHome's entry of the bridge from its time on Wi-Fi, until the bridge works on the cable
CONF_REPLACES: Final = "replaces"
CONF_SSID = "ssid"
