# Add the bridge to Home Assistant

This comes after you [set up the bridge](bridges.md). The ESP-NOW integration connects the bridge to Home Assistant, and adds the page where you pair your devices.

You need Home Assistant 2026.10 or later, and [its MQTT integration](start.md#mqtt).

## 1. Install the integration {#install-the-integration}

**The short way:** [open the integration in your Home Assistant](https://my.home-assistant.io/redirect/hacs_repository/?owner=shakogegia&repository=espnow2mqtt&category=integration). The link opens the Marketplace, or HACS on a Home Assistant older than 2026.11, which asks if it should add the repository. Then select **Install**, and restart Home Assistant if it asks.

The Marketplace adds a repository only with a GitHub account. If it asks for one, connect it and open the link again.

If the link doesn't find your Home Assistant, add the integration by hand.

**Home Assistant 2026.11 or later**

1. Open **Settings > Marketplace** and select **Add from link** in the upper right corner.
2. Enter `shakogegia/espnow2mqtt` and select **Add**. If you haven't connected a GitHub account yet, the Marketplace asks for one.
3. Open **ESP-NOW (espnow2mqtt)** in the list and select **Install**. Restart Home Assistant if it asks.

**With HACS**

1. In HACS, open the menu with the three dots and select **Custom repositories**.
2. Enter `shakogegia/espnow2mqtt`, choose the type **Integration** and add it.
3. Download **ESP-NOW (espnow2mqtt)** and restart Home Assistant.

You can also do this before you have a bridge.

## 2. Add the bridge {#add}

Open **Settings > Devices & services**.

- **A bridge on Wi-Fi:** if it runs, **ESP-NOW** is listed as discovered. Add it. For your first bridge, it asks for [the MQTT login of the bridge](#mqtt-login). If it isn't listed, select **Add integration** and search for ESP-NOW.
- **A bridge on a USB cable:** plug it into the computer that runs Home Assistant. If **ESP-NOW** isn't there yet, select **Add integration** and search for it. Then open it, select **Add a USB bridge**, and select its port.

**ESP-NOW** is now in the sidebar, and shows the bridge as online.

**Next:** connect your devices, [with ESPHome](esphome.md) or [with Arduino](arduino.md), or [try the test device](test-device.md) first.

## The MQTT login of the bridge {#mqtt-login}

A bridge on Wi-Fi connects to your MQTT broker by itself, so it needs the address of the broker and a login. Home Assistant asks for them when you add your first bridge on Wi-Fi, gives them to the bridge, and keeps them for your next one.

- **Broker:** leave it empty if the broker runs on the same computer as Home Assistant, as the Mosquitto app does. Otherwise enter the name or the address of its computer.
- **Port:** 1883, unless your broker uses another one. The bridge connects without TLS. A [bridge that you build in ESPHome](install.md#tls) can use TLS.
- **User name and password:** with the Mosquitto app, every user of Home Assistant can log in to the broker. Make one for your bridges under **Settings > People > Users**, with a name such as `bridges`. The names `homeassistant` and `addons` are taken. With a broker of your own, make a user there, or use the login that you entered in Home Assistant's MQTT integration.

If the bridge can't connect with them, the form says why and asks again.

The login goes to the bridge through the ESPHome integration, [sealed](design.md#sealed-secrets) so that only the bridge can read it. That needs a bridge with version 0.48.0 or later. For an older one, install [its update](bridge.md#updates) first.

To change what the next bridge gets, open **Settings > Devices & services > ESP-NOW**, open the menu with the three dots and select **Reconfigure**. A bridge that is set up keeps the login that it has. If it [can't connect any more](troubleshooting.md#mqtt-login), **Connect** on its card gives it the new one.

A bridge on a USB cable needs no login, because it uses the MQTT connection of Home Assistant.

## MQTT or ESPHome?

The bridge always needs MQTT. All your devices reach Home Assistant through it. The ESPHome integration can't replace it, because it shows only the bridge and not your devices.

The bridge can still be listed as discovered under **ESPHome**. What to do there depends on how you installed it:

- **From the browser:** leave it. Adding **ESP-NOW** adds it for you, and updates and backups need it. If ESPHome has the bridge already and [wants something from you](troubleshooting.md#esphome-entry), answer that first.
- **Built in ESPHome:** add it too, with the `key` under `api` in its config. The [backup](backup.md) and the channel of a bridge on a network cable need it, together with the lines under `actions:` in the config. If you select **Ignore**, everything else still works.

## Without the integration

A bridge on Wi-Fi from the browser also works with ESPHome's integration alone. You then don't get the **ESP-NOW** page.

1. In **Settings > Devices & services**, add the bridge that ESPHome discovered.
2. In **Developer tools > Actions**, search for `connect_mqtt`, fill in the user name and password of your MQTT broker and run it. Leave the host empty if the broker runs on the same machine as Home Assistant. The bridge keeps the login if it works, and says why if it doesn't.

The bridge then also shows up under the MQTT integration, with **Pair new devices** and the other controls.
