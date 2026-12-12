#pragma once

#include <stdint.h>

namespace webRules {
constexpr uint32_t MaxTvocPpb = 99999;

struct Rules {
    float humidityOn;
    float humidityOff;
    uint32_t tvocOn;
    uint32_t tvocOff;
};

void begin();
const Rules& current();
bool valid(const Rules& rules);
bool save(const Rules& rules);
bool reset();
}
