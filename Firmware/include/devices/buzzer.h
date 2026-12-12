#pragma once
#include <Arduino.h>

namespace buzzer {
void begin();
void beep(uint32_t durationMs = 80);
void off();
void poll(uint32_t now);
}
