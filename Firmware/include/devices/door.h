#pragma once
#include <Arduino.h>

namespace door {
void begin();
bool poll(); // true on a debounced open edge
bool isClosed(); // shared, debounced state
bool rawIsClosed(); // immediate interlock input
bool uvAllowed();
}
