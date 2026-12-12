#pragma once

#include <stdint.h>

namespace config {
constexpr uint32_t DISPLAY_PERIOD_MS = 500;

// Default thresholds for automatic hysteresis control.
constexpr float HUMIDITY_ON = 70.0f;
constexpr float HUMIDITY_OFF = 60.0f;
constexpr float TEMP_HIGH_ON_C = 38.0f;
constexpr float TEMP_HIGH_OFF_C = 35.0f;
constexpr float HEATER_OFF_C = TEMP_HIGH_ON_C;
constexpr uint32_t TVOC_ON_PPB = 1000;
constexpr uint32_t TVOC_OFF_PPB = 600;

// Manual run limits (ms).
constexpr uint32_t MANUAL_FAN_MS = 600000;
constexpr uint32_t MANUAL_HEATER_MS = 300000;
constexpr uint32_t MANUAL_IONIZER_MS = 300000;

// UV periodic cycle when door is stably closed in automatic mode: 5 min ON, 10 min REST.
constexpr uint32_t UV_CYCLE_MS = 300000;
constexpr uint32_t UV_REST_MS = 600000;
constexpr bool AUTO_UV_ON_CLOSE = true;
}
