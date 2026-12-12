#include "devices/buzzer.h"
#include "hardware_config.h"

namespace {
uint32_t offAt = 0;

void drive(bool on) {
    digitalWrite(hw::ACTIVE_BUZZER, (on == hw::BUZZER_ACTIVE_HIGH) ? HIGH : LOW);
}
}

namespace buzzer {
void begin() {
    drive(false);
    pinMode(hw::ACTIVE_BUZZER, OUTPUT);
}

void beep(uint32_t durationMs) {
    drive(true);
    offAt = millis() + durationMs;
}

void off() {
    drive(false);
    offAt = 0;
}

void poll(uint32_t now) {
    if (offAt && static_cast<int32_t>(now - offAt) >= 0) {
        drive(false);
        offAt = 0;
    }
}
}
