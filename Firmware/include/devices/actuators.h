#pragma once
#include <Arduino.h>

namespace actuators {
enum Channel : uint8_t {
    FAN,
    HEATER,
    UV,
    IONIZER,
    COUNT
};

enum class FanLevel : uint8_t {
    Off,
    Low,
    Medium,
    High
};

void begin();
void poll(uint32_t nowMs);
bool set(Channel channel, bool on);
bool setFan(FanLevel level);
FanLevel fanLevel();
bool fanAvailable();
bool isOn(Channel channel);
void allOff();
const char* name(Channel channel);
int fromName(const String& name);
}
