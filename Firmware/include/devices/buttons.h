#pragma once
#include <Arduino.h>

namespace buttons {
enum Event : uint8_t {
    NONE = 0,
    MODE = 1,
    SELECT = 2,
    TOGGLE = 4
};

void begin();
uint8_t poll(uint32_t now);
}
