If Home Assistant runs in Docker, [give it the port first](#docker).

1. [Install the ESP-NOW integration](integration.md#install-the-integration), and add **ESP-NOW** under **Settings > Devices & services** if it isn't there yet.
2. Plug the bridge into the computer that runs Home Assistant. Close ESPHome's log if it is open, because it uses the same port.
3. Under **Settings > Devices & services**, open **ESP-NOW** and select **Add a USB bridge**. Select its port.

**ESP-NOW** is now in the sidebar, and shows the bridge as online. It uses the broker and the login of Home Assistant's MQTT integration, so there is no password to enter. Home Assistant lets it use only the [topics of a bridge](design.md#mqtt-topics). If its card says that something is wrong, see [A bridge on USB doesn't connect](troubleshooting.md#usb-bridge). If the bridge had devices before and they don't come back within a few minutes, [change its channel](troubleshooting.md#usb-channel).

### Home Assistant in Docker {#docker}

A container sees only the ports that you give it.

1. Plug the bridge into the computer and find its name:

   ```sh
   ls /dev/serial/by-id/
   ```

   On a chip with USB built in, such as an ESP32-S3, C3 or C6, it starts with `usb-Espressif` and ends with the MAC address of the board. A board with a serial chip has the name of that chip, such as `CP2102`.

2. Add it to `devices` in your compose file, with your own name behind `by-id/`. Keep what is there already, such as a Zigbee stick:

   ```yaml
   services:
     homeassistant:
       devices:
         - source: /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_AA:BB:CC:DD:EE:FF-if00
           target: /dev/ttyESPNOW
           permissions: rwm
   ```

   Write it in these three lines. The short form, `source:target`, doesn't work with the colons of a MAC address. This needs Docker Compose 2.29.3 or later, which `docker compose version` shows.

3. Run `docker compose up -d`.
4. When you select the port in Home Assistant, choose **Enter manually** and enter `/dev/ttyESPNOW`.

The name under `by-id` belongs to the board, so it stays the same after a restart and in another USB port. If you unplug the bridge, restart the container after you plug it in again.

With an older Compose, use the short form with the port's other name, such as `/dev/ttyACM0:/dev/ttyESPNOW`. `ls -l /dev/serial/by-id/` shows it. It can change when you plug in another USB device.

In a virtual machine, pass the USB device on to it in the settings of the virtual machine.
