BUILD := build

MBEDTLS_VERSION := 3.6.8
MBEDTLS_SHA256 := bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
MBEDTLS_URL := https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$(MBEDTLS_VERSION)/mbedtls-$(MBEDTLS_VERSION).tar.bz2
MBEDTLS_TARBALL := $(BUILD)/mbedtls-$(MBEDTLS_VERSION).tar.bz2
MBEDTLS_DIR := $(BUILD)/mbedtls-$(MBEDTLS_VERSION)
MBEDTLS_EXTRACTED := $(MBEDTLS_DIR)/.extracted
MBEDCRYPTO := $(MBEDTLS_DIR)/library/libmbedcrypto.a

LIB_SRC := lib/espnow2mqtt/src
LIB_OBJS := $(patsubst $(LIB_SRC)/espnow2mqtt/%.cpp,$(BUILD)/obj/lib/%.o,$(wildcard $(LIB_SRC)/espnow2mqtt/*.cpp))
BRIDGE_SIM_OBJS := $(addprefix $(BUILD)/obj/bridge_sim/,component.o test_component.o platform.o check.o)
TEST_OBJS := $(patsubst test/host/%.cpp,$(BUILD)/obj/test/%.o,$(wildcard test/host/*.cpp))

CXX := g++
CXXFLAGS := -std=c++17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fno-exceptions -fno-rtti \
	-fsanitize=address,undefined -fno-sanitize-recover=all
CPPFLAGS := -I$(LIB_SRC)
LDFLAGS := -fsanitize=address,undefined

PIO := pio

ESPHOME_VERSION := 2026.12.2
ESPHOME_VENV := $(BUILD)/esphome-venv
ESPHOME := $(ESPHOME_VENV)/bin/esphome
ESPHOME_INSTALLED := $(ESPHOME_VENV)/.esphome-$(ESPHOME_VERSION)
export ESPHOME_DATA_DIR := $(CURDIR)/$(BUILD)/esphome

# The simulation runs as separate targets, so that make -j spreads it out.
# E2M_SIM_SEEDS=5000 make -j4 sim runs it for longer.
SIM_SHARDS := 0 1 2 3
SIM_RUNS := $(SIM_SHARDS:%=sim-%)
SEAL := _ZN3e2m8ccm_sealERKNS_3KeyERKSt5arrayIhLm13EENS_8ByteViewES7_

.PHONY: test sim $(SIM_RUNS) target bridge bridge-sim test-device clean

test: $(BUILD)/host_tests $(BUILD)/dump_vectors sim
	$(BUILD)/host_tests
	@if python3 -c 'import cryptography' 2>/dev/null; then \
		$(BUILD)/dump_vectors | python3 -I tools/check_vectors.py; \
	else \
		echo "check_vectors: skipped, python3 has no cryptography package"; \
	fi

sim: $(SIM_RUNS)

$(SIM_RUNS): sim-%: $(BUILD)/sim
	$(BUILD)/sim $* $(words $(SIM_SHARDS))

target:
	$(PIO) run -d test/target

bridge: $(ESPHOME_INSTALLED) firmware/secrets.yaml
	$(ESPHOME) compile firmware/bridge.yaml

# Runs the bridge's ESPHome component on this computer.
bridge-sim: $(BUILD)/bridge_sim
	$(BUILD)/bridge_sim

test-device: examples/test-device/include/secrets.h
	$(PIO) run -d examples/test-device

clean:
	rm -rf $(BUILD) test/target/.pio examples/test-device/.pio

$(ESPHOME_INSTALLED):
	python3 -m venv $(ESPHOME_VENV)
	$(ESPHOME_VENV)/bin/pip install --quiet esphome==$(ESPHOME_VERSION)
	touch $@

# These have no prerequisites, so make never touches a secrets file that exists.
firmware/secrets.yaml:
	cp firmware/secrets.example.yaml $@
	@echo "Created $@ with placeholders. Fill it in before you flash the bridge."

examples/test-device/include/secrets.h:
	cp examples/test-device/include/secrets.example.h $@
	@echo "Created $@ with a placeholder. Set the key before you flash the device."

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

$(BUILD)/sim: $(BUILD)/obj/sim/sim.o $(LIB_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -Wl,--wrap=$(SEAL) -o $@ $^

$(BUILD)/bridge_sim: $(BRIDGE_SIM_OBJS) $(LIB_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^

$(BUILD)/dump_vectors: $(BUILD)/obj/tools/dump_vectors.o $(LIB_OBJS) $(MBEDCRYPTO)
	$(CXX) $(LDFLAGS) -o $@ $^

# Only crypto.cpp sees the mbedTLS headers.
$(BUILD)/obj/lib/crypto.o: private EXTRA_CPPFLAGS := -I$(MBEDTLS_DIR)/include
$(BUILD)/obj/lib/crypto.o: | $(MBEDTLS_EXTRACTED)

$(BUILD)/obj/lib/%.o: $(LIB_SRC)/espnow2mqtt/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(EXTRA_CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/obj/test/%.o: test/host/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/obj/sim/%.o: test/host/sim/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

# As ESPHome compiles it, but with exceptions, which stand for a restart.
$(BRIDGE_SIM_OBJS): private CPPFLAGS += -DUSE_ESP32 -Itest/bridge_component/fake -Icomponents/espnow2mqtt
$(BRIDGE_SIM_OBJS): private CXXFLAGS := $(filter-out -std=c++17 -fno-exceptions,$(CXXFLAGS)) -std=c++20 \
	-Wno-unused-parameter

$(BUILD)/obj/bridge_sim/component.o: components/espnow2mqtt/espnow2mqtt.cpp
$(BUILD)/obj/bridge_sim/test_component.o: test/bridge_component/test_component.cpp
$(BUILD)/obj/bridge_sim/platform.o: test/bridge_component/fake/platform.cpp
$(BUILD)/obj/bridge_sim/check.o: test/host/check.cpp
$(BRIDGE_SIM_OBJS):
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/obj/tools/%.o: tools/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

-include $(LIB_OBJS:.o=.d) $(TEST_OBJS:.o=.d) $(BRIDGE_SIM_OBJS:.o=.d) $(BUILD)/obj/sim/sim.d $(BUILD)/obj/tools/dump_vectors.d
