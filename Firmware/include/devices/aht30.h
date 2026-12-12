#pragma once

#include <stdint.h>

namespace aht30 {
struct Sample {
    float temperatureC = 0;
    float humidity = 0;
    bool valid = false;
};

void begin();
void startCycle(uint32_t now);
bool step(uint32_t now);
const Sample& latest();
}
