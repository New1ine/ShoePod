#pragma once

#include <stdint.h>

namespace ags10 {
struct Sample {
    uint32_t tvocPpb = 0;
    bool valid = false;
    bool warming = true;
};

void begin();
void startCycle(uint32_t now);
bool step(uint32_t now);
void updateWarming(uint32_t now);
const Sample& latest();
const char* debugText();
}
