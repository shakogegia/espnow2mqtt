# Makes the library a component of an ESP-IDF project. PlatformIO and ESPHome
# don't read this file.
file(GLOB sources "src/espnow2mqtt/*.cpp")
idf_component_register(
  SRCS ${sources}
  INCLUDE_DIRS "src"
  PRIV_REQUIRES app_update esp_driver_gpio esp_event esp_hw_support esp_partition esp_timer esp_wifi mbedtls nvs_flash
)
