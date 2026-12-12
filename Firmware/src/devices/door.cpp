#include "devices/door.h"
#include "hardware_config.h"

namespace {
bool sampledClosed = false;
bool stableClosed = false;
uint32_t sampledSince = 0;
}

namespace door {
bool rawIsClosed() {
    return digitalRead(hw::DOOR_SWITCH) == hw::DOOR_CLOSED_LEVEL;
}

bool isClosed() {
    return stableClosed;
}

void begin() {
    pinMode(hw::DOOR_SWITCH, INPUT_PULLUP);
    stableClosed = sampledClosed = rawIsClosed();
    sampledSince = millis();
}

bool poll() {
    const bool closed = rawIsClosed();
    const uint32_t now = millis();
    if (closed != sampledClosed) {
        sampledClosed = closed;
        sampledSince = now;
    }
    if (closed == stableClosed || now - sampledSince < hw::DOOR_DEBOUNCE_MS) {
        return false;
    }
    stableClosed = closed;
    return !stableClosed;
}

bool uvAllowed() {
    return hw::UV_ENABLED && stableClosed && sampledClosed && rawIsClosed() &&
           millis() - sampledSince >= hw::DOOR_UV_STABLE_MS;
}
}
