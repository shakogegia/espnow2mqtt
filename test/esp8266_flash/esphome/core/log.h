// Instead of ESPHome's own: nothing is logged.
#pragma once
#define ESPHOME_LOG_TAG(name, tag) [[maybe_unused]] static const char *const name = tag
#define ESP_LOGE(...) (void) 0
#define ESP_LOGW(...) (void) 0
#define ESP_LOGD(...) (void) 0
#define ESP_LOGVV(...) (void) 0
