BUILD := build

MBEDTLS_VERSION := 3.6.8
MBEDTLS_SHA256 := bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
MBEDTLS_URL := https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$(MBEDTLS_VERSION)/mbedtls-$(MBEDTLS_VERSION).tar.bz2
MBEDTLS_TARBALL := $(BUILD)/mbedtls-$(MBEDTLS_VERSION).tar.bz2
MBEDTLS_DIR := $(BUILD)/mbedtls-$(MBEDTLS_VERSION)
MBEDTLS_EXTRACTED := $(MBEDTLS_DIR)/.extracted
MBEDCRYPTO := $(MBEDTLS_DIR)/library/libmbedcrypto.a

LIB_SRC := lib/espnow2mqtt/src
LIB_OUT := $(BUILD)/obj/lib
LIB_OBJS := $(patsubst $(LIB_SRC)/espnow2mqtt/%.cpp,$(LIB_OUT)/%.o,$(wildcard $(LIB_SRC)/espnow2mqtt/*.cpp))
BRIDGE_SIM_OBJS := $(addprefix $(BUILD)/obj/bridge_sim/,component.o flash.o antenna.o board_pins.o cable_power.o channel_scan.o chip_temperature.o color_led.o led.o long_range.o mqtt_connection.o mqtt_login.o own_channel.o signed_updates.o usb_connection.o usb_update.o way_back.o computer.o platform.o ota_backend.o check.o)
BRIDGE_SIM_MAINS := $(addprefix $(BUILD)/obj/bridge_sim/,test_component.o test_random.o usb_bridge.o)
DEVICE_SIM_OBJS := $(addprefix $(BUILD)/obj/device_sim/,component.o attributes.o test_device.o check.o)
ENTITIES := $(BUILD)/entities
ENTITIES_OBJS := $(addprefix $(BUILD)/obj/entities/,component.o attributes.o test_entities.o check.o)
# The parts of ESPHome that test-entities runs.
ENTITIES_PARTS := core $(addprefix components/,binary_sensor button climate cover fan host ir_rf_base light lock number radio_frequency remote_base select sensor switch text text_sensor valve water_heater)
TEST_OBJS := $(patsubst test/host/%.cpp,$(BUILD)/obj/test/%.o,$(wildcard test/host/*.cpp))
# What test-esp8266-flash starts from: a release that kept the pairing of an ESP8266 in one place. The two
# after it, up to 0.30.0, have the same code for that.
FLASH_RELEASE := v0.28.1
FLASH_RELEASED_SRC := $(BUILD)/versions/$(FLASH_RELEASE)/lib/espnow2mqtt/src
FLASH_OUT := $(BUILD)/obj/esp8266_flash
FLASH_OBJS := $(addprefix $(FLASH_OUT)/,test_flash.o chip.o check.o preferences.o this/firmware.o this/esp8266_device.o released/firmware.o released/esp8266_device.o)

CXX := g++
CXXFLAGS := -std=c++17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fno-exceptions -fno-rtti \
	-fsanitize=address,undefined -fno-sanitize-recover=all
LIB_FLAGS :=
CPPFLAGS := -I$(LIB_SRC) $(LIB_FLAGS)
LDFLAGS := -fsanitize=address,undefined

PIO := pio
OPENSCAD := openscad

# The ESP8266's compiler and libraries, which PlatformIO installs.
ESP8266_PACKAGES := $(HOME)/.platformio/packages
ESP8266_CXX := $(ESP8266_PACKAGES)/toolchain-xtensa/bin/xtensa-lx106-elf-g++
ESP8266_CORE := $(ESP8266_PACKAGES)/framework-arduinoespressif8266/cores/esp8266
ESP8266_SDK := $(ESP8266_PACKAGES)/framework-arduinoespressif8266/tools/sdk
ESP8266_CXXFLAGS := -std=gnu++17 -Os -Wall -Wextra -DESP8266 -DMMU_IRAM_SIZE=0x8000 -D__ets__ -mlongcalls \
	-mtext-section-literals -fno-exceptions -fno-rtti -fno-builtin -fno-tree-loop-distribute-patterns \
	-ffunction-sections -fdata-sections
ESP8266_SRC := $(wildcard test/esp8266/*.S test/esp8266/*.cpp) \
	$(addprefix test/host/,check.cpp test_crypto.cpp test_cpace.cpp test_protocol.cpp test_pairing.cpp test_flash_log.cpp) \
	$(filter-out %_device.cpp,$(wildcard $(LIB_SRC)/espnow2mqtt/*.cpp))

# What test-versions compares with this code. The first one stands for devices that nobody
# has updated for a long time, and the last one is a recent release. The code has to work
# with both. Add a release here if it changed the protocol. Keep v0.6.0: the guides promise
# that a paired device from that version on works with every newer bridge.
OLD_RELEASES := v0.6.0 v0.11.0 v0.21.0 v0.44.0
OLD_RELEASE_URL := https://github.com/shakogegia/espnow2mqtt/archive/refs/tags

# The bridge's chip: make bridge CHIP=esp32s3
CHIP := esp32

HA_VENV := $(BUILD)/ha-venv
PAGE_VENV := $(BUILD)/page-venv
# The tests of Home Assistant and of the page run in this many processes. Each one has its own
# Home Assistant, broker and browser. To run them one after another: make test-page TEST_PROCESSES=0
TEST_PROCESSES := 4
# Home Assistant needs Python 3.14 or later.
HA_PYTHON = $(shell command -v python3.14 || echo python3)

ESPHOME_VERSION := 2026.12.2
ESPHOME_VENV := $(BUILD)/esphome-venv
ESPHOME := $(ESPHOME_VENV)/bin/esphome
ESPHOME_INSTALLED := $(ESPHOME_VENV)/.esphome-$(ESPHOME_VERSION)
export ESPHOME_DATA_DIR := $(CURDIR)/$(BUILD)/esphome

# The simulation runs as separate targets, so that make -j spreads it out.
# E2M_SIM_SEEDS=5000 make -j4 sim runs it for longer, as the workflow "Long simulation" does every week.
SIM_SHARDS := 0 1 2 3
SIM_RUNS := $(SIM_SHARDS:%=sim-%)
SEAL := _ZN3e2m8ccm_sealERKNS_3KeyERKSt5arrayIhLm13EENS_8ByteViewES7_

.PHONY: esphome test test-esp8266 test-esp8266-flash simulate-bridge sim $(SIM_RUNS) target bridge installer bridge-usb bridge-ethernet bridge-sim device-sim test-entities test-versions examples examples-esp8266 esphome-examples esphome-esp8266 test-yaml test-ha test-page pictures enclosure test-enclosure clean

test: $(BUILD)/host_tests $(BUILD)/dump_vectors sim
	$(BUILD)/host_tests
	python3 test/tools/test_changelog.py
	@if python3 -c 'import cryptography' 2>/dev/null; then \
		$(BUILD)/dump_vectors | python3 -I tools/check_vectors.py && \
		python3 test/tools/test_ota.py; \
	else \
		echo "check_vectors and test_ota: skipped, python3 has no cryptography package"; \
	fi

# The crypto, the packets, the pairing in the flash and the use of the stack on an emulated ESP8266 processor,
# with the libraries of the real one. Needs QEMU: apt install qemu-system-misc
test-esp8266: $(BUILD)/esp8266_tests.elf
	timeout 60 qemu-system-xtensa -M sim -cpu lx106 -nographic -monitor none -semihosting -kernel $<

# What an ESP8266 keeps in its flash, on an emulated one that loses its power in any write or erase: the
# library's own code, ESPHome's preferences and our component's part between them. A device goes from
# $(FLASH_RELEASE) to this version and keeps its bridge.
test-esp8266-flash: $(BUILD)/esp8266_flash_tests
	$(BUILD)/esp8266_flash_tests

sim: $(SIM_RUNS)

$(SIM_RUNS): sim-%: $(BUILD)/sim
	$(BUILD)/sim $* $(words $(SIM_SHARDS))

target:
	$(PIO) run -d test/target

bridge: $(ESPHOME_INSTALLED) firmware/secrets.yaml
	$(ESPHOME) -s source ../components -s chip $(CHIP) compile firmware/bridge-chip.yaml

# Only installs ESPHome, for tools/firmware.py.
esphome: $(ESPHOME_INSTALLED)

# The bridge for the browser installer, without secrets.
installer: $(ESPHOME_INSTALLED)
	$(ESPHOME) -s source ../components -s chip $(CHIP) compile firmware/bridge-installer.yaml

# The bridge for a USB cable instead of Wi-Fi, without secrets.
bridge-usb: $(ESPHOME_INSTALLED)
	$(ESPHOME) -s source ../components -s chip $(CHIP) compile firmware/bridge-usb.yaml

# The bridge for a network cable instead of Wi-Fi, for a WT32-ETH01.
bridge-ethernet: $(ESPHOME_INSTALLED) firmware/secrets.yaml
	$(ESPHOME) -s source ../components compile firmware/bridge-ethernet.yaml

# Runs the bridge's ESPHome component on this computer, with Wi-Fi, with a USB cable and with a network cable.
bridge-sim: $(BUILD)/bridge_sim
	$(BUILD)/bridge_sim
	E2M_USB=1 $(BUILD)/bridge_sim
	E2M_ETHERNET=1 $(BUILD)/bridge_sim

# Runs the ESPHome component of a device on this computer.
device-sim: $(BUILD)/device_sim
	$(BUILD)/device_sim

# The same component with the lights, covers, thermostats and so on of ESPHome's own code.
test-entities: $(BUILD)/test_entities
	ESPHOME_PREFDIR=$(ENTITIES)/prefs ASAN_OPTIONS=detect_leaks=0 $(BUILD)/test_entities

# Old bridges with new devices, and the other way around.
test-versions: $(OLD_RELEASES:%=$(BUILD)/versions/%/test_versions)
	@for test in $^; do echo "$$test"; $$test || exit 1; done

# PlatformIO keeps what it compiled here. The examples of a board have the Arduino core in
# common, so only the first one compiles it.
examples examples-esp8266: export PLATFORMIO_BUILD_CACHE_DIR := $(CURDIR)/$(BUILD)/platformio

# Arduino devices, for every chip in their platformio.ini.
BOARDS := esp32 esp32-s2 esp32-s3 esp32-c3 esp32-c5 esp32-c6
examples:
	$(PIO) run -d examples/mains $(BOARDS:%=-e %)
	$(PIO) run -d examples/battery $(BOARDS:%=-e %)
	$(PIO) run -d examples/remote $(BOARDS:%=-e %)
	$(PIO) run -d examples/climate $(BOARDS:%=-e %)
	$(PIO) run -d examples/light $(BOARDS:%=-e %)

# Apart from the others, because it installs another compiler.
ESP8266_BOARDS := d1_mini nodemcuv2 esp01_1m
examples-esp8266:
	$(PIO) run -d examples/mains $(ESP8266_BOARDS:%=-e %)
	$(PIO) run -d examples/battery-esp8266 -e d1_mini -e nodemcuv2
	$(PIO) run -d examples/light -e d1_mini

# ESPHome devices.
esphome-examples: $(ESPHOME_INSTALLED)
	$(ESPHOME) -s source ../../components compile examples/esphome/sensor.yaml
	$(ESPHOME) -s source ../../components compile examples/esphome/battery.yaml
	$(ESPHOME) -s source ../../components compile examples/esphome/test-device.yaml
	$(ESPHOME) compile test/esphome/updates.yaml
	$(ESPHOME) compile test/esphome/device-types-esp32.yaml

esphome-esp8266: $(ESPHOME_INSTALLED)
	$(ESPHOME) -s source ../../components compile examples/esphome/esp8266.yaml
	$(ESPHOME) -s source ../../components compile examples/esphome/esp8266-battery.yaml
	$(ESPHOME) compile test/esphome/updates-esp8266.yaml
	$(ESPHOME) compile test/esphome/device-types-esp8266.yaml

# What the ESPHome components accept, refuse and generate. Compiles nothing.
test-yaml: $(ESPHOME_INSTALLED)
	$(ESPHOME_VENV)/bin/python test/esphome/test_device_yaml.py
	$(ESPHOME_VENV)/bin/python test/esphome/test_bridge_yaml.py
	$(ESPHOME_VENV)/bin/python test/esphome/test_website_configs.py
	$(ESPHOME_VENV)/bin/python test/esphome/test_starter.py
	$(ESPHOME_VENV)/bin/python test/esphome/test_guides.py

# The blueprint and the bridge's messages in Home Assistant itself.
test-ha: $(HA_VENV)/.installed $(BUILD)/dump_messages $(BUILD)/usb_bridge
	DUMP_MESSAGES=$(CURDIR)/$(BUILD)/dump_messages $(HA_VENV)/bin/python -m pytest -q \
		-p no:cacheprovider -o asyncio_mode=auto -n $(TEST_PROCESSES) home-assistant/tests

# The ESP-NOW page in a browser, with Home Assistant, a broker and simulate_bridge.py.
# Needs mosquitto, and Chrome or another Chromium: make test-page E2M_BROWSER=/path/to/chromium
export E2M_BROWSER
test-page: $(PAGE_VENV)/.installed
	PYTEST_DISABLE_PLUGIN_AUTOLOAD=1 $(PAGE_VENV)/bin/python -m pytest -q \
		-p no:cacheprovider -p xdist -n $(TEST_PROCESSES) home-assistant/page

# The pictures of the page in the docs. Run it after a change that shows in them.
pictures: $(PAGE_VENV)/.installed
	PYTEST_DISABLE_PLUGIN_AUTOLOAD=1 $(PAGE_VENV)/bin/python -m pytest -q \
		-p no:cacheprovider home-assistant/page/take_pictures.py

# The STL files of the case. They are in the repo, so that nobody needs OpenSCAD
# to print one. Run this after a change to bridge.scad: make -j4 enclosure
CASE_BOARDS := c3_supermini xiao devkitc_v4 devkit_v1 s3_devkitc
# Each board also has a case for an external antenna, such as xiao-antenna
CASES := $(CASE_BOARDS) $(CASE_BOARDS:%=%-antenna)
CASE_STLS := $(foreach case,$(CASES),enclosure/stl/$(case)-base.stl enclosure/stl/$(case)-lid.stl)
enclosure: $(CASE_STLS)

$(CASE_STLS): CASE_WORDS = $(subst -, ,$(basename $(@F)))
$(CASE_STLS): enclosure/bridge.scad
	@mkdir -p $(@D)
	$(OPENSCAD) -q --export-format binstl -D 'board="$(firstword $(CASE_WORDS))"' -D 'part="$(lastword $(CASE_WORDS))"' \
		-D 'antenna="$(if $(filter antenna,$(CASE_WORDS)),yes,no)"' -o $@ $<

# Nothing overlaps, the parts are solid, and the STL files match bridge.scad.
test-enclosure:
	OPENSCAD=$(OPENSCAD) python3 test/enclosure/test_case.py $(CASES)

# Plays a bridge on an MQTT broker, to work on the page in Home Assistant.
# make simulate-bridge ARGS="--host 192.0.2.1"
simulate-bridge: $(HA_VENV)/.installed
	$(HA_VENV)/bin/python tools/simulate_bridge.py $(ARGS)

$(HA_VENV)/.installed: home-assistant/tests/requirements.txt
$(PAGE_VENV)/.installed: home-assistant/page/requirements.txt
$(HA_VENV)/.installed $(PAGE_VENV)/.installed:
	@$(HA_PYTHON) -c 'import sys; sys.exit(sys.version_info < (3, 14))' || { \
		echo "Home Assistant needs Python 3.14 or later, and $(HA_PYTHON) is not." >&2; \
		echo "Install python3.14, or run: make $(MAKECMDGOALS) HA_PYTHON=/path/to/python3.14" >&2; \
		exit 1; \
	}
	$(HA_PYTHON) -m venv --clear $(@D)
	$(@D)/bin/pip install --quiet -r $<
	touch $@

clean:
	rm -rf $(BUILD) test/target/.pio examples/*/.pio

$(ESPHOME_INSTALLED):
	python3 -m venv $(ESPHOME_VENV)
	$(ESPHOME_VENV)/bin/pip install --quiet esphome==$(ESPHOME_VERSION)
	touch $@

# It has no prerequisites, so make never touches a secrets file that exists.
firmware/secrets.yaml:
	cp firmware/secrets.example.yaml $@
	@echo "Created $@ with placeholders. Fill it in before you flash the bridge."

$(MBEDTLS_TARBALL):
	@mkdir -p $(@D)
	curl -fsSL -o $@.part $(MBEDTLS_URL)
	echo "$(MBEDTLS_SHA256)  $@.part" | sha256sum -c -
	mv $@.part $@

$(MBEDTLS_EXTRACTED): $(MBEDTLS_TARBALL)
	tar -xjf $< -C $(BUILD)
	touch $@

$(MBEDCRYPTO): $(MBEDTLS_EXTRACTED)
	$(MAKE) -C $(MBEDTLS_DIR)/library libmbedcrypto.a

$(BUILD)/host_tests: $(LIB_OBJS) $(TEST_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^

$(ESP8266_CXX):
	$(PIO) pkg install -d examples/battery-esp8266 -e d1_mini

$(BUILD)/esp8266_tests.elf: $(ESP8266_SRC) $(wildcard $(LIB_SRC)/espnow2mqtt/*.h) test/host/check.h test/esp8266/link.ld | $(ESP8266_CXX)
	@mkdir -p $(@D)
	$(ESP8266_CXX) $(CPPFLAGS) -Itest/host -isystem $(ESP8266_CORE) -isystem $(ESP8266_SDK)/include $(ESP8266_CXXFLAGS) -nostdlib \
		-T test/esp8266/link.ld -Wl,--gc-sections $(ESP8266_SRC) $(ESP8266_CORE)/StackThunk.cpp $(ESP8266_SDK)/lib/libbearssl.a \
		-lstdc++ -lm -lc -lgcc -o $@

$(BUILD)/sim: $(BUILD)/obj/sim/sim.o $(BUILD)/obj/test/signer.o $(LIB_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -Wl,--wrap=$(SEAL) -o $@ $^

# As in components/espnow2mqtt/__init__.py
$(BUILD)/bridge_sim $(BUILD)/usb_bridge: private LDFLAGS += -Wl,--wrap=esp_ota_set_boot_partition
$(BUILD)/bridge_sim: $(BUILD)/obj/bridge_sim/test_component.o $(BUILD)/obj/bridge_sim/test_random.o $(BUILD)/obj/test/signer.o $(BRIDGE_SIM_OBJS) $(LIB_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^

# The same bridge with a real cable, for test-ha.
$(BUILD)/usb_bridge: $(BUILD)/obj/bridge_sim/usb_bridge.o $(BRIDGE_SIM_OBJS) $(LIB_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^

$(BUILD)/device_sim: $(DEVICE_SIM_OBJS) $(LIB_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^

$(BUILD)/test_entities: $(ENTITIES_OBJS) $(ENTITIES)/libesphome.a $(LIB_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^ -lpthread

# This Makefile compiles the old library too, in a namespace of its own.
.PRECIOUS: $(BUILD)/versions/%/lib/.extracted $(BUILD)/versions/%/old.a
$(BUILD)/versions/%/test_versions: $(BUILD)/obj/versions/test_versions.o $(BUILD)/obj/versions/check.o $(BUILD)/obj/test/signer.o $(BUILD)/versions/this.a $(BUILD)/versions/%/old.a $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^

# From git if it has the release. A download in GitHub Actions has only the newest commit.
$(BUILD)/versions/%/lib/.extracted:
	@mkdir -p $(@D)
	if git rev-parse --quiet --verify refs/tags/$* >/dev/null; then \
		git archive --prefix=$*/ -o $(BUILD)/versions/$*.tar.gz $* lib; \
	else \
		curl -fsSL -o $(BUILD)/versions/$*.tar.gz $(OLD_RELEASE_URL)/$*.tar.gz; \
	fi
	tar -xzf $(BUILD)/versions/$*.tar.gz -C $(BUILD)/versions/$* --strip-components 1 --wildcards '*/lib/*'
	touch $@

$(BUILD)/versions/%/old.a: $(BUILD)/versions/%/lib/.extracted test/versions/side.cpp test/versions/sides.h $(MBEDTLS_EXTRACTED)
	$(MAKE) LIB_SRC=$(BUILD)/versions/$*/$(LIB_SRC) LIB_OUT=$(BUILD)/versions/$*/obj \
		LIB_FLAGS="-w -De2m=e2m_old -DE2M_RELEASE=$$(echo $* | awk -F '[v.]' '{ print $$2 * 10000 + $$3 * 100 + $$4 }')" \
		LIBRARY_AND_SIDE=$@.new $@.new
	mv $@.new $@

LIBRARY_AND_SIDE := $(BUILD)/versions/this.a
$(LIBRARY_AND_SIDE): $(LIB_OBJS) $(LIB_OUT)/side.o
	@mkdir -p $(@D)
	rm -f $@
	$(AR) rcs $@ $^

$(LIB_OUT)/side.o: test/versions/side.cpp
$(BUILD)/obj/versions/test_versions.o: test/versions/test_versions.cpp
$(BUILD)/obj/versions/check.o: test/host/check.cpp
$(BUILD)/obj/versions/test_versions.o: private CPPFLAGS += -Itest/host
$(LIB_OUT)/side.o $(BUILD)/obj/versions/test_versions.o $(BUILD)/obj/versions/check.o:
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(filter-out -std=c++17,$(CXXFLAGS)) -std=c++20 -MMD -MP -c $< -o $@

$(BUILD)/dump_vectors $(BUILD)/dump_messages: $(BUILD)/%: $(BUILD)/obj/tools/%.o $(LIB_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^

$(BUILD)/esp8266_flash_tests: $(FLASH_OBJS) $(BUILD)/versions/this.a $(BUILD)/versions/$(FLASH_RELEASE)/old.a $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^

$(FLASH_OUT)/test_flash.o: test/esp8266_flash/test_flash.cpp
$(FLASH_OUT)/chip.o: test/esp8266_flash/chip.cpp
$(FLASH_OUT)/check.o: test/host/check.cpp
$(FLASH_OUT)/test_flash.o $(FLASH_OUT)/chip.o $(FLASH_OUT)/check.o:
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) -Itest/host $(CXXFLAGS) -MMD -MP -c $< -o $@

# The code for the chip is compiled as for an ESP8266, with test/esp8266_flash/sdk for its core, once from
# the release and once from here. ESPHome's parts are its own.
FLASH_CXXFLAGS := $(filter-out -std=c++17 -Wpedantic,$(CXXFLAGS)) -std=gnu++20 -DESP8266 -Itest/esp8266_flash/sdk
FLASH_ESPHOME := -Itest/esp8266_flash -Icomponents/espnow2mqtt_device -isystem $(ESPHOME_VENV)/lib/python3*/site-packages
FLASH_RELEASED := -I$(FLASH_RELEASED_SRC) -De2m=e2m_old

$(FLASH_OUT)/this/esp8266_device.o: $(LIB_SRC)/espnow2mqtt/esp8266_device.cpp
	@mkdir -p $(@D)
	$(CXX) -I$(LIB_SRC) $(FLASH_CXXFLAGS) -MMD -MP -c $< -o $@

$(FLASH_OUT)/this/firmware.o: test/esp8266_flash/firmware.cpp $(ESPHOME_INSTALLED)
	@mkdir -p $(@D)
	$(CXX) -I$(LIB_SRC) $(FLASH_CXXFLAGS) $(FLASH_ESPHOME) -MMD -MP -c $< -o $@

$(FLASH_OUT)/released/esp8266_device.o: $(BUILD)/versions/$(FLASH_RELEASE)/lib/.extracted
	@mkdir -p $(@D)
	$(CXX) $(FLASH_RELEASED) $(FLASH_CXXFLAGS) -w -c $(FLASH_RELEASED_SRC)/espnow2mqtt/esp8266_device.cpp -o $@

$(FLASH_OUT)/released/firmware.o: test/esp8266_flash/firmware.cpp $(BUILD)/versions/$(FLASH_RELEASE)/lib/.extracted $(ESPHOME_INSTALLED)
	@mkdir -p $(@D)
	$(CXX) $(FLASH_RELEASED) -DE2M_RELEASED $(FLASH_CXXFLAGS) $(FLASH_ESPHOME) -MMD -MP -c $< -o $@

# ESPHome finds its sector by the address of _SPIFFS_end, which the linker script of a real firmware gives.
# Here it is a call of the chip, so that a test can choose the layout.
$(FLASH_OUT)/preferences.o: $(ESPHOME_INSTALLED) $(wildcard test/esp8266_flash/esphome/core/*.h test/esp8266_flash/sdk/*.h)
	@mkdir -p $(@D)
	$(CXX) $(FLASH_CXXFLAGS) $(FLASH_ESPHOME) -w -include esphome/core/defines.h '-D_SPIFFS_end=(*chip_fs_end())' \
		-c $(ESPHOME_VENV)/lib/python3*/site-packages/esphome/components/esp8266/preferences.cpp -o $@

# Only crypto.cpp, random.cpp and the tests' signer see the mbedTLS headers.
$(LIB_OUT)/crypto.o $(LIB_OUT)/random.o: private EXTRA_CPPFLAGS := -I$(MBEDTLS_DIR)/include
$(LIB_OUT)/crypto.o $(LIB_OUT)/random.o: | $(MBEDTLS_EXTRACTED)

$(BUILD)/obj/test/signer.o: private EXTRA_CPPFLAGS := -I$(MBEDTLS_DIR)/include
$(BUILD)/obj/test/signer.o: | $(MBEDTLS_EXTRACTED)

$(LIB_OUT)/%.o: $(LIB_SRC)/espnow2mqtt/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(EXTRA_CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/obj/test/%.o: test/host/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(EXTRA_CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/obj/sim/%.o: test/host/sim/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

# The simulated flash checks an update with MD5.
$(BUILD)/obj/bridge_sim/ota_backend.o: private EXTRA_CPPFLAGS := -I$(MBEDTLS_DIR)/include
$(BUILD)/obj/bridge_sim/ota_backend.o: | $(MBEDTLS_EXTRACTED)

# As ESPHome compiles it, but with exceptions, which stand for a restart.
$(BRIDGE_SIM_OBJS) $(BRIDGE_SIM_MAINS): private CPPFLAGS += -DUSE_ESP32 -DUSE_MQTT -DUSE_ESPNOW2MQTT_TEMPERATURE -DUSE_ESPNOW2MQTT_LONG_RANGE -DUSE_ESPNOW2MQTT_SIGNED_UPDATES -Itest/bridge_component/fake -Icomponents/espnow2mqtt
$(BRIDGE_SIM_OBJS) $(BRIDGE_SIM_MAINS): private CXXFLAGS := $(filter-out -std=c++17 -fno-exceptions,$(CXXFLAGS)) -std=c++20 \
	-Wno-unused-parameter

$(BUILD)/obj/bridge_sim/component.o: components/espnow2mqtt/espnow2mqtt.cpp
$(BUILD)/obj/bridge_sim/flash.o: components/espnow2mqtt/flash.cpp
$(BUILD)/obj/bridge_sim/antenna.o: components/espnow2mqtt/antenna.cpp
$(BUILD)/obj/bridge_sim/board_pins.o: components/espnow2mqtt/board_pins.cpp
$(BUILD)/obj/bridge_sim/cable_power.o: components/espnow2mqtt/cable_power.cpp
$(BUILD)/obj/bridge_sim/channel_scan.o: components/espnow2mqtt/channel_scan.cpp
$(BUILD)/obj/bridge_sim/chip_temperature.o: components/espnow2mqtt/chip_temperature.cpp
$(BUILD)/obj/bridge_sim/color_led.o: components/espnow2mqtt/color_led.cpp
$(BUILD)/obj/bridge_sim/led.o: components/espnow2mqtt/led.cpp
$(BUILD)/obj/bridge_sim/long_range.o: components/espnow2mqtt/long_range.cpp
$(BUILD)/obj/bridge_sim/mqtt_connection.o: components/espnow2mqtt/mqtt_connection.cpp
$(BUILD)/obj/bridge_sim/mqtt_login.o: components/espnow2mqtt/mqtt_login.cpp
$(BUILD)/obj/bridge_sim/own_channel.o: components/espnow2mqtt/own_channel.cpp
$(BUILD)/obj/bridge_sim/signed_updates.o: components/espnow2mqtt/signed_updates.cpp
$(BUILD)/obj/bridge_sim/usb_connection.o: components/espnow2mqtt/usb_connection.cpp
$(BUILD)/obj/bridge_sim/usb_update.o: components/espnow2mqtt/ota/usb_update.cpp
$(BUILD)/obj/bridge_sim/way_back.o: components/espnow2mqtt/way_back.cpp
$(BUILD)/obj/bridge_sim/test_component.o: test/bridge_component/test_component.cpp
$(BUILD)/obj/bridge_sim/test_random.o: test/bridge_component/test_random.cpp
$(BUILD)/obj/bridge_sim/usb_bridge.o: test/bridge_component/usb_bridge.cpp
$(BUILD)/obj/bridge_sim/computer.o: test/bridge_component/computer.cpp
$(BUILD)/obj/bridge_sim/platform.o: test/bridge_component/fake/platform.cpp
$(BUILD)/obj/bridge_sim/ota_backend.o: test/bridge_component/fake/ota_backend.cpp
$(BUILD)/obj/bridge_sim/check.o: test/host/check.cpp
$(BRIDGE_SIM_OBJS) $(BRIDGE_SIM_MAINS):
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(EXTRA_CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(DEVICE_SIM_OBJS): private CPPFLAGS += -DUSE_ESP32 -Itest/device_component/fake -Icomponents/espnow2mqtt_device
$(DEVICE_SIM_OBJS): private CXXFLAGS := $(filter-out -std=c++17,$(CXXFLAGS)) -std=c++20 -Wno-unused-parameter

$(BUILD)/obj/device_sim/component.o: components/espnow2mqtt_device/espnow2mqtt_device.cpp
$(BUILD)/obj/device_sim/attributes.o: components/espnow2mqtt_device/attribute_entities.cpp
$(BUILD)/obj/device_sim/test_device.o: test/device_component/test_device.cpp
$(BUILD)/obj/device_sim/check.o: test/host/check.cpp
$(DEVICE_SIM_OBJS):
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

# ESPHome's sources with our defines.h, which ESPHome otherwise writes for each build. They have
# to be in one folder, because ESPHome includes that file from the folder of its own files.
$(ENTITIES)/.copied: $(ESPHOME_INSTALLED) $(wildcard test/entities/esphome/*/*.h test/entities/esphome/*/*/*.h) Makefile
	rm -rf $(ENTITIES)
	mkdir -p $(ENTITIES)/src/esphome/components
	cd $(ESPHOME_VENV)/lib/python3*/site-packages/esphome && \
		for part in $(ENTITIES_PARTS); do cp -r $$part $(CURDIR)/$(ENTITIES)/src/esphome/$$part || exit 1; done
	cp -r test/entities/esphome $(ENTITIES)/src/
	touch $@

ENTITIES_FLAGS := -DUSE_HOST -isystem $(ENTITIES)/src
ENTITIES_CXXFLAGS := $(filter-out -std=c++17 -O1,$(CXXFLAGS)) -std=gnu++20 -Wno-unused-parameter

$(ENTITIES)/libesphome.a: $(ENTITIES)/.copied
	find $(ENTITIES)/src -name '*.cpp' | xargs -P 4 -I{} $(CXX) $(ENTITIES_FLAGS) $(ENTITIES_CXXFLAGS) -w -c {} -o {}.o
	ar rcs $@ $$(find $(ENTITIES)/src -name '*.o')

$(ENTITIES_OBJS): private CPPFLAGS += -Icomponents/espnow2mqtt_device $(ENTITIES_FLAGS)
$(ENTITIES_OBJS): private CXXFLAGS := $(ENTITIES_CXXFLAGS)

$(BUILD)/obj/entities/component.o: components/espnow2mqtt_device/espnow2mqtt_device.cpp
$(BUILD)/obj/entities/attributes.o: components/espnow2mqtt_device/attribute_entities.cpp
$(BUILD)/obj/entities/test_entities.o: test/entities/test_entities.cpp
$(BUILD)/obj/entities/check.o: test/host/check.cpp
$(ENTITIES_OBJS): $(ENTITIES)/.copied
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $(filter %.cpp,$^) -o $@

$(BUILD)/obj/tools/%.o: tools/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

-include $(LIB_OBJS:.o=.d) $(LIB_OUT)/side.d $(BUILD)/obj/versions/test_versions.d $(TEST_OBJS:.o=.d) $(BRIDGE_SIM_OBJS:.o=.d) $(BRIDGE_SIM_MAINS:.o=.d) $(DEVICE_SIM_OBJS:.o=.d) $(ENTITIES_OBJS:.o=.d) $(FLASH_OBJS:.o=.d) $(BUILD)/obj/sim/sim.d $(BUILD)/obj/tools/dump_vectors.d $(BUILD)/obj/tools/dump_messages.d
