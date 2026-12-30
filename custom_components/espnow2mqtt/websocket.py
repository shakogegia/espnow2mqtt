"""The commands of the page. All of them are for administrators only."""

from typing import Any

from homeassistant.components import websocket_api
from homeassistant.core import HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.dispatcher import async_dispatcher_connect
import probatio

from .approvals import valid_request
from .backup import valid_key
from .channels import HIGHEST
from .const import DOMAIN, MAX_PAIRING_CODE, SIGNAL_CHANGED, WATCHERS
from .firmware import FirmwareError
from .hub import PLACE_SPEEDS, Hub
from .starter import BOOT_PINS, EXAMPLES

# Each field is a string that the hub checks
LINK = {
    probatio.Required(field): str
    for field in ("source", "trigger", "when", "target", "control", "command")
} | {probatio.Optional("only_if", default=""): str}


@callback
def async_register_commands(hass: HomeAssistant) -> None:
    """Register the commands once, because Home Assistant can't remove them."""
    for command in (
        ws_subscribe,
        ws_pair,
        ws_stop_pairing,
        ws_set_long_range,
        ws_forget,
        ws_install,
        ws_build,
        ws_decide,
        ws_change_links,
        ws_hide_automation,
        ws_try_links,
        ws_remove_device,
        ws_find_place,
        ws_keep_entities,
        ws_replacement,
        ws_replace_device,
        ws_remove_bridge,
        ws_backup_key,
        ws_set_backup_key,
        ws_create_in_esphome,
        ws_create_firmware_key,
        ws_set_firmware_key,
        ws_firmware_key,
        ws_set_led,
        ws_set_antenna,
        ws_set_channel,
        ws_suggest_channel,
        ws_take_over,
        ws_connect_bridge,
        ws_set_battery,
        ws_set_connection,
        ws_move_device,
    ):
        websocket_api.async_register_command(hass, command)


def get_hub(hass: HomeAssistant) -> Hub:
    """Return the running hub."""
    entries = hass.config_entries.async_loaded_entries(DOMAIN)
    if not entries:
        raise HomeAssistantError("ESP-NOW is not set up")
    return entries[0].runtime_data


def _pairing_code(value: Any) -> str:
    # The bridge counts bytes
    if not isinstance(value, str) or len(value.encode()) > MAX_PAIRING_CODE:
        raise probatio.Invalid(f"expected at most {MAX_PAIRING_CODE} bytes of text")
    return value


@websocket_api.require_admin
@websocket_api.websocket_command({probatio.Required("type"): f"{DOMAIN}/subscribe"})
@callback
def ws_subscribe(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Send everything that the page shows, now and after each change."""

    @callback
    def send() -> None:
        entries = hass.config_entries.async_loaded_entries(DOMAIN)
        data = (
            {"loaded": True, **entries[0].runtime_data.snapshot()} if entries else {"loaded": False}
        )
        connection.send_message(websocket_api.event_message(msg["id"], data))

    # Not from the hub, because the page stays open while the config entry reloads
    disconnect = async_dispatcher_connect(hass, SIGNAL_CHANGED, send)
    watchers = hass.data.setdefault(WATCHERS, set())
    watcher = object()
    watchers.add(watcher)

    @callback
    def stop() -> None:
        disconnect()
        watchers.discard(watcher)

    connection.subscriptions[msg["id"]] = stop
    connection.send_result(msg["id"])
    send()
    for entry in hass.config_entries.async_loaded_entries(DOMAIN):
        entry.runtime_data.installs.async_look_at_esphome()
        entry.async_create_background_task(
            hass,
            entry.runtime_data.bridge_actions.async_look_for_updates(),
            "ESP-NOW updates of the bridges",
        )


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/pair",
        probatio.Required("bridge"): str,
        probatio.Optional("code", default=""): _pairing_code,
    }
)
@websocket_api.async_response
async def ws_pair(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Let one device pair during the next two minutes."""
    await get_hub(hass).bridge_actions.async_pair(msg["bridge"], msg["code"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {probatio.Required("type"): f"{DOMAIN}/stop_pairing", probatio.Required("bridge"): str}
)
@websocket_api.async_response
async def ws_stop_pairing(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Stop pairing before the time is up."""
    await get_hub(hass).bridge_actions.async_stop_pairing(msg["bridge"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/set_long_range",
        probatio.Required("bridge"): str,
        probatio.Required("on"): bool,
    }
)
@websocket_api.async_response
async def ws_set_long_range(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Turn Long Range mode of a bridge on or off."""
    await get_hub(hass).bridge_actions.async_set_long_range(msg["bridge"], msg["on"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {probatio.Required("type"): f"{DOMAIN}/forget", probatio.Required("mac"): str}
)
@websocket_api.async_response
async def ws_forget(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Make the bridge delete a device. "confirmed" is false if it didn't say so in time."""
    confirmed = await get_hub(hass).async_forget(msg["mac"])
    connection.send_result(msg["id"], {"confirmed": confirmed})


@websocket_api.require_admin
@websocket_api.websocket_command(
    {probatio.Required("type"): f"{DOMAIN}/install", probatio.Required("mac"): str}
)
@websocket_api.async_response
async def ws_install(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Install the newest firmware on a device."""
    await get_hub(hass).installs.async_install(msg["mac"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/build",
        probatio.Required("mac"): str,
        # The espnow2mqtt that the device should get. Without it, ESPHome builds what it has.
        probatio.Optional("version"): str,
    }
)
@websocket_api.async_response
async def ws_build(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Start a build in ESPHome. It installs the firmware, also if the page is closed by then."""
    get_hub(hass).installs.async_build(msg["mac"], msg.get("version"))
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/decide",
        probatio.Required("mac"): str,
        probatio.Required("request"): valid_request,
        # Null forgets the answer
        probatio.Required("allowed"): probatio.Any(bool, None),
    }
)
@websocket_api.async_response
async def ws_decide(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Allow or refuse what a device asked for."""
    await get_hub(hass).async_decide(msg["mac"], msg["request"], msg["allowed"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/change_links",
        probatio.Required("bridge"): str,
        probatio.Optional("remove", default=[]): [LINK],
        probatio.Optional("add", default=[]): [LINK],
        # What is added is turned off for now
        probatio.Optional("paused", default=False): bool,
    }
)
@websocket_api.async_response
async def ws_change_links(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Change what devices do to each other without Home Assistant."""
    await get_hub(hass).direct.async_change(
        msg["bridge"], msg["remove"], msg["add"], paused=msg["paused"]
    )
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/hide_automation",
        probatio.Required("entity_id"): str,
        # What the page would say about it: a link, or that it can move
        probatio.Required("about"): probatio.All(str, probatio.Length(max=300)),
        probatio.Required("hidden"): bool,
    }
)
@websocket_api.async_response
async def ws_hide_automation(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Say no more about an automation next to direct control, or do so again."""
    await get_hub(hass).automations.async_hide(msg["entity_id"], msg["about"], hidden=msg["hidden"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/try_links",
        probatio.Required("bridge"): str,
        probatio.Required("links"): probatio.All([LINK], probatio.Length(min=1, max=16)),
    }
)
@websocket_api.async_response
async def ws_try_links(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Let a bridge do now what it does by itself after a press, and say what came of it."""
    results = await get_hub(hass).direct.async_try(msg["bridge"], msg["links"])
    connection.send_result(msg["id"], {"results": results})


@websocket_api.require_admin
@websocket_api.websocket_command(
    {probatio.Required("type"): f"{DOMAIN}/remove_device", probatio.Required("mac"): str}
)
@websocket_api.async_response
async def ws_remove_device(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Remove a device from Home Assistant without the bridge."""
    await get_hub(hass).async_remove_device(msg["mac"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/find_place",
        probatio.Required("mac"): str,
        probatio.Optional("per_second", default=2): probatio.In(PLACE_SPEEDS),
        probatio.Optional("way"): str,
    }
)
@websocket_api.async_response
async def ws_find_place(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Send how well the bridge hears a device, again and again until the page unsubscribes."""

    @callback
    def tell(place: dict[str, Any]) -> None:
        connection.send_message(websocket_api.event_message(msg["id"], place))

    stop = await get_hub(hass).async_find_place(msg["mac"], tell, msg["per_second"], msg.get("way"))
    connection.subscriptions[msg["id"]] = stop
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {probatio.Required("type"): f"{DOMAIN}/keep_entities", probatio.Required("mac"): str}
)
@websocket_api.async_response
async def ws_keep_entities(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Let a device replace the one that it was in ESPHome's integration, once that is gone."""
    get_hub(hass).async_keep_entities(msg["mac"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/replacement",
        probatio.Required("mac"): str,
        probatio.Required("by"): str,
    }
)
@websocket_api.async_response
async def ws_replacement(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Say what is kept if another device takes the place of this one."""
    connection.send_result(msg["id"], get_hub(hass).replacement(msg["mac"], msg["by"]))


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/replace_device",
        probatio.Required("mac"): str,
        probatio.Required("by"): str,
    }
)
@websocket_api.async_response
async def ws_replace_device(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Let another device take the place of this one."""
    await get_hub(hass).async_replace_device(msg["mac"], msg["by"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {probatio.Required("type"): f"{DOMAIN}/remove_bridge", probatio.Required("name"): str}
)
@websocket_api.async_response
async def ws_remove_bridge(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Remove a bridge that is gone from Home Assistant without the bridge."""
    await get_hub(hass).async_remove_bridge(msg["name"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command({probatio.Required("type"): f"{DOMAIN}/backup_key"})
@callback
def ws_backup_key(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Return the backup key, for a copy outside Home Assistant."""
    connection.send_result(msg["id"], {"key": get_hub(hass).backup_key.key})


@websocket_api.require_admin
@websocket_api.websocket_command(
    {probatio.Required("type"): f"{DOMAIN}/set_backup_key", probatio.Required("key"): str}
)
@callback
def ws_set_backup_key(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Use the key of an earlier Home Assistant."""
    try:
        # Not in the schema, because Home Assistant logs a value that doesn't fit
        key = valid_key(msg["key"])
    except ValueError as err:
        raise HomeAssistantError(
            translation_domain=DOMAIN, translation_key="invalid_backup_key"
        ) from err
    get_hub(hass).backup_key.async_set(key)
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/create_in_esphome",
        probatio.Required("name"): probatio.All(str, probatio.Length(max=64)),
        probatio.Required("chip"): probatio.In(BOOT_PINS),
        probatio.Optional("example", default=None): probatio.Any(None, probatio.In(EXAMPLES)),
    }
)
@websocket_api.async_response
async def ws_create_in_esphome(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Make the config of a new device in ESPHome."""
    file = await get_hub(hass).installs.async_create_in_esphome(
        msg["name"].strip(), msg["chip"], msg["example"]
    )
    connection.send_result(msg["id"], {"file": file})


@websocket_api.require_admin
@websocket_api.websocket_command({probatio.Required("type"): f"{DOMAIN}/create_firmware_key"})
@websocket_api.async_response
async def ws_create_firmware_key(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Make the key that signs firmware for the devices, if there is none."""
    await get_hub(hass).firmware.async_create_key()
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {probatio.Required("type"): f"{DOMAIN}/set_firmware_key", probatio.Required("key"): str}
)
@callback
def ws_set_firmware_key(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Sign with a key that the devices know already."""
    try:
        get_hub(hass).firmware.async_set_key(msg["key"])
    except FirmwareError as err:
        raise HomeAssistantError(translation_domain=DOMAIN, translation_key=err.key) from err
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command({probatio.Required("type"): f"{DOMAIN}/firmware_key"})
@callback
def ws_firmware_key(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Return the private key, for a copy outside Home Assistant."""
    connection.send_result(msg["id"], {"key": get_hub(hass).firmware.private_key})


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/set_led",
        probatio.Required("bridge"): str,
        # Null for no LED
        probatio.Required("pin"): probatio.Any(None, probatio.All(int, probatio.Range(0, 99))),
        probatio.Optional("inverted", default=False): bool,
        # For an LED that takes its color as data
        probatio.Optional("color", default=False): bool,
    }
)
@websocket_api.async_response
async def ws_set_led(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Set the pin of the LED on the bridge's board."""
    await get_hub(hass).bridge_actions.async_set_led(
        msg["bridge"], msg["pin"], inverted=msg["inverted"], color=msg["color"]
    )
    connection.send_result(msg["id"])


PINS = probatio.All([probatio.All(int, probatio.Range(0, 99))], probatio.Length(max=4))


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/set_antenna",
        probatio.Required("bridge"): str,
        # The pins by the level that they need. None at all if the board has nothing to switch.
        probatio.Required("low"): PINS,
        probatio.Required("high"): PINS,
    }
)
@websocket_api.async_response
async def ws_set_antenna(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Choose the antenna of a bridge whose board has more than one."""
    await get_hub(hass).bridge_actions.async_set_antenna(msg["bridge"], msg["low"], msg["high"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/set_channel",
        probatio.Required("bridge"): str,
        probatio.Required("channel"): probatio.All(int, probatio.Range(1, HIGHEST)),
    }
)
@websocket_api.async_response
async def ws_set_channel(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Set the Wi-Fi channel of a bridge that has no Wi-Fi."""
    await get_hub(hass).bridge_actions.async_set_channel(msg["bridge"], msg["channel"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/suggest_channel",
        probatio.Required("bridge"): str,
    }
)
@websocket_api.async_response
async def ws_suggest_channel(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Return which channel is good for a bridge that has no Wi-Fi. That takes some seconds."""
    connection.send_result(
        msg["id"], await get_hub(hass).bridge_actions.async_suggest_channel(msg["bridge"])
    )


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/take_over",
        probatio.Required("bridge"): str,
        probatio.Required("old"): str,
    }
)
@websocket_api.async_response
async def ws_take_over(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Let a new bridge take the place of one that is gone."""
    await get_hub(hass).bridge_actions.async_take_over(msg["bridge"], msg["old"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {probatio.Required("type"): f"{DOMAIN}/connect_bridge", probatio.Required("bridge"): str}
)
@websocket_api.async_response
async def ws_connect_bridge(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Give a bridge that is not on MQTT the login of Home Assistant."""
    await get_hub(hass).bridge_actions.async_connect_bridge(msg["bridge"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/set_battery",
        probatio.Required("mac"): str,
        probatio.Required("capacity"): probatio.All(int, probatio.Range(1, 1_000_000)),
        probatio.Required("sleep_current"): probatio.All(int, probatio.Range(1, 1_000_000)),
        probatio.Optional("board"): probatio.All(str, probatio.Length(min=1, max=64)),
    }
)
@callback
def ws_set_battery(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Remember the capacity of a device's battery in mAh, and its current in deep sleep in µA.

    The board is the id of one in frontend/boards.js, if the current comes from there.
    """
    get_hub(hass).set_battery(msg["mac"], msg["capacity"], msg["sleep_current"], msg.get("board"))
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/set_connection",
        probatio.Required("mac"): str,
        # "direct" or the MAC address of a relay, and none to let the device choose
        probatio.Required("connection"): probatio.Any(None, str),
    }
)
@websocket_api.async_response
async def ws_set_connection(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Choose how a device reaches its bridge."""
    await get_hub(hass).async_set_connection(msg["mac"], msg["connection"])
    connection.send_result(msg["id"])


@websocket_api.require_admin
@websocket_api.websocket_command(
    {
        probatio.Required("type"): f"{DOMAIN}/move_device",
        probatio.Required("mac"): str,
        probatio.Required("bridge"): str,
    }
)
@websocket_api.async_response
async def ws_move_device(
    hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]
) -> None:
    """Give a device to another bridge."""
    await get_hub(hass).async_move_device(msg["mac"], msg["bridge"])
    connection.send_result(msg["id"])
