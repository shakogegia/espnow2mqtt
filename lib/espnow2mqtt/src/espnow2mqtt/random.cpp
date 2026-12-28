#include "espnow2mqtt/random.h"

// An ESP8266 has its own in esp8266_device.cpp. This is not in crypto.cpp, so that the tests of
// that one can use PSA for the rest.
#ifndef ESP8266

#include <psa/crypto.h>

namespace e2m {

bool fill_random(uint8_t* out, size_t size) {
  return psa_crypto_init() == PSA_SUCCESS && psa_generate_random(out, size) == PSA_SUCCESS;
}

}  // namespace e2m

#endif
