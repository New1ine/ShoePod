#pragma once
#include <stdint.h>

namespace networkClock {
void begin();
void poll();
uint32_t epoch();
// Writes an empty string before the system clock is valid.
void format(char (&text)[6]);
}
