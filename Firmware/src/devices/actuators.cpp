#include "devices/actuators.h"
#include "devices/door.h"
#include "hardware_config.h"

namespace {
constexpr uint8_t fanPwmChannel = 0;
constexpr uint8_t fanPwmBits = 12; // 12-bit covers ~19 Hz to 19.5 kHz on 80 MHz APB_CLK.
constexpr uint32_t fanMaxDuty = (1u << fanPwmBits) - 1;
constexpr uint8_t fanPercent[] = {
    0, hw::FAN_PWM_LOW_PERCENT, hw::FAN_PWM_MID_PERCENT, hw::FAN_PWM_HIGH_PERCENT
};
constexpr uint8_t gatePins[actuators::COUNT] = {
    hw::FAN_GATE, hw::HEATER_GATE, hw::UV_GATE, hw::IONIZER_GATE
};
bool states[actuators::COUNT] = {};
constexpr const char* names[actuators::COUNT] = {"fan", "heater", "uv", "ion"};
actuators::FanLevel currentFan = actuators::FanLevel::Off;
bool pwmReady = false;
bool fanKickstarting = false;
uint32_t fanKickstartStartMs = 0;

static_assert(sizeof(fanPercent) / sizeof(fanPercent[0]) ==
                  static_cast<uint8_t>(actuators::FanLevel::High) + 1,
    "Every fan level needs a duty cycle");
static_assert(hw::FAN_PWM_LOW_PERCENT > 0 && hw::FAN_PWM_LOW_PERCENT < hw::FAN_PWM_MID_PERCENT &&
                  hw::FAN_PWM_MID_PERCENT < hw::FAN_PWM_HIGH_PERCENT &&
                  hw::FAN_PWM_HIGH_PERCENT <= 100,
    "Fan PWM presets must be in increasing order");
}

namespace actuators {
void begin() {
    for (const uint8_t pin : gatePins) {
        digitalWrite(pin, LOW);
        pinMode(pin, OUTPUT);
    }
    if (hw::FAN_PWM_ENABLED) {
        pwmReady = ledcSetup(fanPwmChannel, hw::FAN_PWM_HZ, fanPwmBits) != 0;
        if (pwmReady) {
            ledcWrite(fanPwmChannel, 0);
            ledcAttachPin(hw::FAN_GATE, fanPwmChannel);
        } else {
            Serial.println("fan: PWM initialization failed");
        }
    }
}

bool set(Channel channel, bool on) {
    if (channel >= COUNT) {
        return false;
    }
    if (channel == FAN) {
        return setFan(on ? FanLevel::High : FanLevel::Off);
    }
    if (channel == UV && on && !door::uvAllowed()) {
        return false;
    }
    if (states[channel] != on) {
        states[channel] = on;
        digitalWrite(gatePins[channel], on ? HIGH : LOW);
        Serial.printf("%s: %s\n", names[channel], on ? "ON" : "OFF");
    }
    return true;
}

bool setFan(FanLevel level) {
    if (level != FanLevel::Off && !fanAvailable()) {
        return false;
    }
    if (!hw::FAN_PWM_ENABLED && level != FanLevel::Off) {
        level = FanLevel::High;
    }
    if (currentFan == level) {
        return true;
    }

    const bool wasOff = (currentFan == FanLevel::Off);
    const uint8_t percent = fanPercent[static_cast<uint8_t>(level)];
    if (pwmReady) {
        if (wasOff && level != FanLevel::Off && hw::FAN_KICKSTART_MS > 0 && percent < 100) {
            ledcWrite(fanPwmChannel, fanMaxDuty);
            fanKickstarting = true;
            fanKickstartStartMs = millis();
            Serial.printf("fan: %u%% PWM (kickstart %lu ms)\n",
                static_cast<unsigned>(percent),
                static_cast<unsigned long>(hw::FAN_KICKSTART_MS));
        } else {
            fanKickstarting = false;
            ledcWrite(fanPwmChannel, fanMaxDuty * percent / 100);
            Serial.printf("fan: %u%% PWM\n", static_cast<unsigned>(percent));
        }
    } else {
        fanKickstarting = false;
        digitalWrite(hw::FAN_GATE, percent ? HIGH : LOW);
        Serial.printf("fan: %s\n", percent ? "ON" : "OFF");
    }
    currentFan = level;
    states[FAN] = level != FanLevel::Off;
    return true;
}

void poll(uint32_t nowMs) {
    if (!fanKickstarting || !pwmReady) {
        return;
    }
    if (nowMs - fanKickstartStartMs >= hw::FAN_KICKSTART_MS) {
        fanKickstarting = false;
        const uint8_t percent = fanPercent[static_cast<uint8_t>(currentFan)];
        ledcWrite(fanPwmChannel, fanMaxDuty * percent / 100);
        Serial.printf("fan: kickstart done -> %u%% PWM\n", static_cast<unsigned>(percent));
    }
}

FanLevel fanLevel() {
    return currentFan;
}

bool fanAvailable() {
    return !hw::FAN_PWM_ENABLED || pwmReady;
}

bool isOn(Channel channel) {
    return channel < COUNT && states[channel];
}

void allOff() {
    set(UV, false);
    set(HEATER, false);
    set(IONIZER, false);
    set(FAN, false);
}

const char* name(Channel channel) {
    return channel < COUNT ? names[channel] : "?";
}

int fromName(const String& value) {
    for (uint8_t i = 0; i < COUNT; ++i) {
        if (value == names[i]) {
            return i;
        }
    }
    return -1;
}
}
