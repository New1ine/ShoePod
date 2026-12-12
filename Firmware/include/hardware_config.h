#pragma once

#include <Arduino.h>

// All numbers are ESP32 GPIO numbers, not physical header positions.
namespace hw {
constexpr uint8_t I2C_SDA = 21;
constexpr uint8_t I2C_SCL = 22;
constexpr uint32_t I2C_HZ = 10000; // AGS10 maximum is 15 kHz.
constexpr uint8_t AGS10_ADDRESS = 0x1A;

constexpr uint8_t OLED_SCK = 18;
constexpr uint8_t OLED_MOSI = 23;
constexpr uint8_t OLED_CS = 5;
constexpr uint8_t OLED_DC = 17;
constexpr uint8_t OLED_RESET = 16;

// U1 pins 6–9. Each AO3400A gate has an external 10 kOhm pull-down.
constexpr uint8_t FAN_GATE = 27;
constexpr bool FAN_PWM_ENABLED = true;
// 2-wire 5V brushless fan (3-5V working, 4.5V startup): low-frequency PWM + kick-start.
constexpr uint32_t FAN_PWM_HZ = 60;
constexpr uint8_t FAN_PWM_LOW_PERCENT = 80;
constexpr uint8_t FAN_PWM_MID_PERCENT = 90;
constexpr uint8_t FAN_PWM_HIGH_PERCENT = 100;
constexpr uint32_t FAN_KICKSTART_MS = 300;
constexpr uint8_t HEATER_GATE = 26;
constexpr uint8_t IONIZER_GATE = 25;
constexpr uint8_t UV_GATE = 33;

constexpr uint8_t ACTIVE_BUZZER = 32;
constexpr bool BUZZER_ACTIVE_HIGH = true;

constexpr uint8_t DOOR_SWITCH = 19;
// PCB physical order from left to right: SW1(GPIO14) = Mode/Page, SW2(GPIO13) = Select, SW3(GPIO4) = Toggle/OK.
constexpr uint8_t BUTTON_MODE = 14;
constexpr uint8_t BUTTON_SELECT = 13;
constexpr uint8_t BUTTON_TOGGLE = 4;
// Connect each dry contact between its GPIO and GND. Firmware enables INPUT_PULLUP.
constexpr uint8_t DOOR_CLOSED_LEVEL = LOW;
constexpr uint8_t BUTTON_PRESSED_LEVEL = LOW;
constexpr bool BUTTONS_ENABLED = true;
// Enable only after the MC-38 and independent UV power interlock are wired.
constexpr bool UV_ENABLED = true;
constexpr uint32_t DOOR_DEBOUNCE_MS = 40;
constexpr uint32_t DOOR_UV_STABLE_MS = 100;

constexpr uint32_t SENSOR_PERIOD_MS = 2500;
constexpr uint32_t BUTTON_DEBOUNCE_MS = 20;
} // namespace hw
