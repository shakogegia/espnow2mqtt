1. [Install the ESP-NOW integration](integration.md#install-the-integration), and add **ESP-NOW** under **Settings > Devices & services** if it isn't there yet.
2. Plug the bridge into the computer that runs Home Assistant. Close ESPHome's log if it is open, because it uses the same port.
3. Under **Settings > Devices & services**, open **ESP-NOW** and select **Connect a USB bridge**. Select its port.

**ESP-NOW** is now in the sidebar, and shows the bridge as online. It uses the broker and the login of Home Assistant's MQTT integration, so there is no password to enter. Home Assistant lets it use only the [topics of a bridge](design.md#mqtt-topics). If its card says that something is wrong, see [A bridge on USB doesn't connect](troubleshooting.md#usb-bridge).

Does Home Assistant run in a container or in a virtual machine? Then hand the USB port over to it first. In Docker, that is `devices` in the compose file, with the name of the port under `/dev/serial/by-id`.
