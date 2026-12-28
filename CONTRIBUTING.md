# Contributing

Bug reports, fixes, documentation and test results from real boards are all welcome.

## Report a result or a bug

There are many different boards, so a report that a board works helps as much as a bug report. [Open an issue](https://github.com/shakogegia/espnow2mqtt/issues/new/choose) and pick the form that fits. Remove passwords, keys and pairing codes from logs.

Report security problems privately. [SECURITY.md](SECURITY.md) says how.

## Change the code

For anything bigger than a fix, open an issue first, so that nobody writes something that doesn't fit.

1. Fork the repo and make a branch. Name it after the change, such as `feature/rename-bridges` or `fix/lost-commands`.
2. Make the change, with a test for it.
3. Run the checks below that cover it. GitHub Actions runs the ones that your change can affect, and all of them for a new version. `tools/ci_jobs.py` has the list.
4. If users will notice the change, add a file in `changes/`, as [its README](changes/README.md) says. Leave `CHANGELOG.md` alone.
5. Open a pull request.

| You changed | Run | Needs |
|---|---|---|
| `lib/` | `make -j3 test` and `make -j3 test-versions` | `g++`, `make`, `curl`, Python 3 |
| `components/espnow2mqtt` | `make bridge-sim` and `make bridge` | The first build downloads several GB |
| `components/espnow2mqtt_device` | `make device-sim`, `make test-entities`, `make test-yaml` and `make esphome-examples` | |
| What an ESP8266 keeps in its flash | `make test-esp8266-flash` | The first run installs ESPHome |
| Discovery messages or the blueprint | `make test-ha` | Python 3.14 and `mosquitto` |
| `custom_components/` | `make test-ha` and `make test-page` | Python 3.14, `mosquitto`, and Chrome for the page |
| How the ESP-NOW page looks | `make pictures`, for the docs | The same |
| The moving pictures at the top of the docs | `node docs/images/diagrams.mjs` | Node.js 22 |
| `examples/` | `make examples` | PlatformIO |
| `enclosure/` | `make -j4 enclosure` and `make test-enclosure` | OpenSCAD |
| `docs/` | `npm ci && npm test && npm run build` in `docs` | Node.js 22 |
| Any Python file | `ruff format` and `ruff check` | [Ruff](https://docs.astral.sh/ruff/) 0.16.9, the version that the checks use |

## All checks

These are all the commands, for when you want to run more than the table above asks for.

| Command | What it does |
|---|---|
| `make -j3 test` | Runs the library's tests and a simulation of the bridge with several devices over a bad radio and an attacker who replays packets |
| `make bridge-sim` | Runs the bridge's ESPHome component on this computer |
| `make test-versions` | Runs older versions of the library with this one: old bridges with new devices, and the other way around |
| `make test-esp8266-flash` | Runs the storage code of an ESP8266 device on an emulated flash that loses its power in any write or erase: from the last release to this version, for a sketch and for ESPHome |
| `make test-ha` | Gives the bridge's messages and the blueprint to Home Assistant's own code. Needs Python 3.14 or later |
| `make test-yaml` | Checks what the ESPHome device component accepts and refuses |
| `make bridge` | Builds the bridge firmware. It is for the ESP32, and `CHIP=esp32s3` picks another chip |
| `make examples`, `make esphome-examples` | Builds the example devices |
| `make test-enclosure` | Checks that the printable case fits the boards. Needs OpenSCAD |
| `make target` | Builds the library on its own for a chip |
| `npm ci && npm run dev` in `docs` | Shows the website on this computer. Needs Node.js 22 |

The tests need `g++`, `make`, `curl` and Python 3. `make test-ha` needs Python 3.14 or later: it uses `python3.14` if that is on the `PATH`, and otherwise `python3`. To use another interpreter, run `make test-ha HA_PYTHON=/path/to/python3.14`. `make test-ha` and `make test-page` run four tests at a time. With `TEST_PROCESSES=0` they run them one after another. The firmware builds need PlatformIO, and the first ESPHome build downloads several GB of tools. `E2M_SIM_SEEDS=5000 make -j3 sim` runs the simulation for longer.

## Where things are

- `lib/espnow2mqtt` holds the protocol and both sides of it. It has no dependency on ESPHome, and all but the `esp32_*` files run on a computer. Most changes belong here.
- `enclosure/` has the printable case. `make enclosure` writes the STL files from `bridge.scad`.
- `components/` connects the library to ESPHome.
- `test/host` has the tests and a simulation with a bad radio, power losses and an attacker. Every week, GitHub runs that simulation for much longer.
- [`docs/protocol.md`](docs/protocol.md) is the reference for every byte. Change it together with the code.

Users have [a promise](docs/bridge.md#devices-keep-working): a paired device with firmware from version 0.6.0 or later keeps working with every newer bridge. So a change to the packet format, to pairing or to what a device keeps in its flash has to leave those devices working. `make test-versions` runs the new bridge with old devices, and the other way around. Only a security fix that can't be made in another way may break the promise, and then the changelog says so at the top.

## Make a release

If there is new firmware since the last release, first run the CI workflow by hand on `main`. It builds everything that a release has, and publishes nothing.

1. Run `tools/version.py 0.2.0` with the new version. It also sees if anything for devices changed since the last release. If not, Home Assistant doesn't offer them the new version.
2. Run `tools/changelog.py 0.2.0`. It moves the files in `changes/` to `CHANGELOG.md`. Start the new section there with what the version brings and what people have to update.
3. Merge that to `main`.

When CI has passed on `main`, the release workflow creates the tag and the GitHub release, and updates the website and the PlatformIO registry. The registry needs the secret `PLATFORMIO_AUTH_TOKEN`, which is what `pio account token` prints. The device library also goes to the repository `espnow2mqtt-arduino`, for the Arduino Library Manager. That needs a deploy key with write access there, and its private part as the secret `ARDUINO_DEPLOY_KEY` here. Without a secret, its step does nothing. The firmware of the bridge gets [a signature](#the-keys-of-the-bridges-updates). Only the commit that sets the version is released, and only if the changelog has a dated section for it. If CI fails on that commit and running it again doesn't help, fix the problem and release the next version.

The title of that commit starts with `Release`. CI on `main` goes by it: it stops its older run on `main` and the CI runs of branches, so that the release gets the runners. When the release is out, or has failed, the release workflow starts the runs of branches again. It leaves a run alone if its branch got a newer commit in between, because that commit has a run of its own. It also leaves the run of a branch `release/...` alone, because the release checked the same.

A release also moves the branch `stable` to its commit, with the workflow **Stable**. What people build in ESPHome comes from that branch, so that they get a release and not the newest commit of `main`. If the workflow fails, run it again by hand under **Actions**. If it still fails, move the branch yourself, with the version that was released:

```sh
git fetch origin tag v0.2.0
git push origin 'v0.2.0^{commit}:refs/heads/stable'
```

Never push anything else to `stable`, and never force it.

### The keys of the bridge's updates

A bridge that was installed from the browser takes only updates that one of the keys in `components/espnow2mqtt/update-keys.txt` signed. [The design](docs/design.md#updates-of-the-bridge) says why. There are two:

| Key | Where its private part is |
|---|---|
| `bridge-signing-key.pem` | The secret `FIRMWARE_SIGNING_KEY` of the environment `firmware-signing` on GitHub, which only `main` can use. GitHub doesn't show it again, so the maintainer has a copy |
| `bridge-spare-key.pem` | Only with the maintainer, away from GitHub |

The job **Sign the firmware of the bridge** in the release workflow signs with the first one. A release without a right signature doesn't go out, because bridges would refuse it.

**If the first key is lost or stolen**, make a new pair with `tools/sign_firmware.py keys`. Its first key becomes the new spare key. In `update-keys.txt`, remove the first line, which is the lost key, and add the public part of the new spare key at the end. So the old spare key is now the first one. Put its private part into the secret, and release. The other new key isn't needed.

**If the spare key is lost or stolen**, replace only its line, the second one, in `update-keys.txt` with a new one, and release. After a theft, do that at once: bridges trust the stolen key until they have the update.

Never replace both lines at once, and never publish a release that the key of an older one can't sign. The job fails if the secret isn't the first key in the file, or if bridges with any older release would refuse the new firmware. If you lost a key after you had replaced the other one, no key may be left for the oldest releases. Then raise `UPDATES_FROM` in `tools/sign_firmware.py`, and say in the changelog that bridges with an older version need a USB cable once.

If you publish your own version of this project, put your own two keys there, and set `UPDATES_FROM` to your first release. Without any key in the file, releases aren't signed and bridges check nothing.

## License

The project uses the [Apache License 2.0](LICENSE), and by contributing you agree that your work is under it too. Don't copy code from ESPHome or other GPL projects into the repo.
