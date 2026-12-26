"""The MQTT connection of a bridge on a USB cable.

Not that of Home Assistant's MQTT integration: only its own connection has its own last will, and
gives it each message once and in the order in which the broker has them.
"""

from collections.abc import Callable, Mapping
import secrets
import ssl
from typing import Any

import certifi
from homeassistant.components import mqtt
from homeassistant.components.mqtt import const
from homeassistant.components.mqtt.util import get_file_path
from homeassistant.const import CONF_PASSWORD, CONF_PORT, CONF_PROTOCOL, CONF_USERNAME
from homeassistant.core import HomeAssistant, callback
from paho.mqtt.client import Client, MQTTMessage
from paho.mqtt.enums import CallbackAPIVersion, MQTTProtocolVersion

KEEPALIVE = 15  # seconds, as the bridge has it on Wi-Fi
LONGEST_PAUSE = 30  # seconds between two attempts to connect

PROTOCOLS = {
    const.PROTOCOL_31: MQTTProtocolVersion.MQTTv31,
    const.PROTOCOL_5: MQTTProtocolVersion.MQTTv5,
}


class Broker:
    """Connects with the server and login of the MQTT integration, again and again until stop."""

    def __init__(  # noqa: PLR0913
        self,
        hass: HomeAssistant,
        config: Mapping[str, Any],
        availability_topic: str,
        *,
        on_connected: Callable[[], None],
        on_disconnected: Callable[[], None],
        on_message: Callable[[str, bytes], None],
    ) -> None:
        """Call the functions in Home Assistant's event loop, and none of them after stop."""
        self._hass = hass
        self.config = config
        self._availability_topic = availability_topic
        self._on_connected = on_connected
        self._on_disconnected = on_disconnected
        self._on_message = on_message
        self._client: Client | None = None
        self._stopped = False

    async def async_start(self) -> None:
        """Connect in the background. It reads the files with the certificates first."""
        client = await self._hass.async_add_executor_job(self._new_client)
        if self._stopped:
            return
        self._client = client
        client.connect_async(
            self.config[mqtt.CONF_BROKER],
            int(self.config.get(CONF_PORT, mqtt.DEFAULT_PORT)),
            KEEPALIVE,
            **({"clean_start": True} if client.protocol == MQTTProtocolVersion.MQTTv5 else {}),
        )
        client.loop_start()

    async def async_stop(self, last_word: str | None) -> None:
        """Say the last word on the availability topic, and disconnect without the last will."""
        self._stopped = True
        if (client := self._client) is None:
            return
        self._client = None
        if last_word is not None:
            client.publish(self._availability_topic, last_word, retain=True)
        client.disconnect()
        await self._hass.async_add_executor_job(client.loop_stop)

    @callback
    def async_publish(self, topic: str, payload: str | bytes, *, retain: bool) -> None:
        """Publish as the bridge does on Wi-Fi, with QoS 0."""
        if self._client:
            self._client.publish(topic, payload, retain=retain)

    @callback
    def async_say(self, availability: str) -> None:
        """Set the availability of the bridge."""
        self.async_publish(self._availability_topic, availability, retain=True)

    @callback
    def async_subscribe(self, topic: str) -> None:
        """Subscribe until the connection ends."""
        if self._client:
            self._client.subscribe(topic)

    @callback
    def async_unsubscribe(self, topic: str) -> None:
        """Unsubscribe."""
        if self._client:
            self._client.unsubscribe(topic)

    def _new_client(self) -> Client:
        config = self.config
        websockets = config.get(const.CONF_TRANSPORT) == const.TRANSPORT_WEBSOCKETS
        protocol = PROTOCOLS.get(config.get(CONF_PROTOCOL, ""), MQTTProtocolVersion.MQTTv311)
        client = Client(
            CallbackAPIVersion.VERSION2,
            f"espnow2mqtt_{secrets.token_hex(5)}",  # 23 characters at most, for every broker
            clean_session=None if protocol == MQTTProtocolVersion.MQTTv5 else True,
            protocol=protocol,
            transport="websockets" if websockets else "tcp",
        )
        if (username := config.get(CONF_USERNAME)) is not None:
            client.username_pw_set(username, config.get(CONF_PASSWORD))
        if websockets:
            client.ws_set_options(
                config.get(const.CONF_WS_PATH, const.DEFAULT_WS_PATH),
                config.get(const.CONF_WS_HEADERS, {}),
            )
        certificate, key, own = (
            get_file_path(option, config.get(option))
            for option in (
                const.CONF_CERTIFICATE,
                const.CONF_CLIENT_KEY,
                const.CONF_CLIENT_CERT,
            )
        )
        if certificate is not None:
            client.tls_set(
                certifi.where() if certificate == "auto" else certificate,
                certfile=own,
                keyfile=key,
                tls_version=ssl.PROTOCOL_TLS_CLIENT,
            )
            if (insecure := config.get(const.CONF_TLS_INSECURE)) is not None:
                client.tls_insecure_set(insecure)
        client.will_set(self._availability_topic, "offline", retain=True)
        client.reconnect_delay_set(1, LONGEST_PAUSE)
        client.on_connect = self._connected
        client.on_disconnect = self._disconnected
        client.on_message = self._message
        return client

    # In the thread of the client

    def _connected(self, _client: Client, _data: Any, _flags: Any, reason: Any, _more: Any) -> None:
        if not reason.is_failure:
            self._hass.loop.call_soon_threadsafe(self._tell, self._on_connected)

    def _disconnected(self, *_: Any) -> None:
        self._hass.loop.call_soon_threadsafe(self._tell, self._on_disconnected)

    def _message(self, _client: Client, _data: Any, message: MQTTMessage) -> None:
        self._hass.loop.call_soon_threadsafe(
            self._tell, self._on_message, message.topic, message.payload
        )

    @callback
    def _tell(self, function: Callable[..., None], *values: Any) -> None:
        if not self._stopped:
            function(*values)
