// Copy this file to secrets.h, which git ignores, and set the key.
#pragma once

// 32 hex digits, the same as test_device_key in firmware/secrets.yaml. Make one
// with: openssl rand -hex 16
constexpr char kDeviceKeyHex[] = "00000000000000000000000000000000";
