#include "devices/buttons.h"
#include "hardware_config.h"

namespace {
struct Button {
    uint8_t pin = 0, raw = HIGH, stable = HIGH;
    uint32_t changedAt = 0;

    void begin(uint8_t gpio) {
        pin = gpio;
        pinMode(pin, INPUT_PULLUP);
        raw = stable = digitalRead(pin);
        changedAt = millis();
    }

    bool pressed(uint32_t now) {
        const uint8_t level = digitalRead(pin);
        if (level != raw) {
            raw = level;
            changedAt = now;
        }
        if (level != stable && now - changedAt >= hw::BUTTON_DEBOUNCE_MS) {
            stable = level;
            return stable == hw::BUTTON_PRESSED_LEVEL;
        }
        return false;
    }
};

Button modeButton, selectButton, toggleButton;
}

namespace buttons {
void begin() {
    if (!hw::BUTTONS_ENABLED) {
        return;
    }
    modeButton.begin(hw::BUTTON_MODE);
    selectButton.begin(hw::BUTTON_SELECT);
    toggleButton.begin(hw::BUTTON_TOGGLE);
}

uint8_t poll(uint32_t now) {
    if (!hw::BUTTONS_ENABLED) {
        return NONE;
    }
    uint8_t events = NONE;
    if (modeButton.pressed(now)) {
        events |= MODE;
    }
    if (selectButton.pressed(now)) {
        events |= SELECT;
    }
    if (toggleButton.pressed(now)) {
        events |= TOGGLE;
    }
    return events;
}
}
