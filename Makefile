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
TEST_OBJS := $(patsubst test/host/%.cpp,$(BUILD)/obj/test/%.o,$(wildcard test/host/*.cpp))

CXX := g++
CXXFLAGS := -std=c++17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fno-exceptions -fno-rtti \
	-fsanitize=address,undefined -fno-sanitize-recover=all
CPPFLAGS := -I$(LIB_SRC)
LDFLAGS := -fsanitize=address,undefined

PIO := pio

.PHONY: test target clean

test: $(BUILD)/host_tests $(BUILD)/dump_vectors
	$(BUILD)/host_tests
	@if python3 -c 'import cryptography' 2>/dev/null; then \
		$(BUILD)/dump_vectors | python3 -I tools/check_vectors.py; \
	else \
		echo "check_vectors: skipped, python3 has no cryptography package"; \
	fi

target:
	$(PIO) run -d test/target

clean:
	rm -rf $(BUILD) test/target/.pio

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

$(BUILD)/obj/tools/%.o: tools/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

-include $(LIB_OBJS:.o=.d) $(TEST_OBJS:.o=.d) $(BUILD)/obj/tools/dump_vectors.d
