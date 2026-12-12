#include "devices/environment.h"
#include <Wire.h>
#include "devices/ags10.h"
#include "devices/aht30.h"
#include "hardware_config.h"

namespace {
constexpr uint32_t ahtPeriodMs = 1000;
constexpr uint32_t agsPeriodMs = hw::SENSOR_PERIOD_MS; // >= 2000 ms per AGS10 datasheet.
constexpr uint32_t busGuardGapMs = 20;                 // Quiet guard time between bus handoffs.

enum class BusOwner : uint8_t {
    None,
    Aht,
    Ags,
};

environment::Reading reading;
BusOwner busOwner = BusOwner::None;
uint32_t lastAhtStart = 0;
uint32_t lastAgsStart = 0;
uint32_t lastBusRelease = 0;

void syncReading() {
    const auto& aht = aht30::latest();
    const auto& ags = ags10::latest();
    reading.temperatureC = aht.temperatureC;
    reading.humidity = aht.humidity;
    reading.ahtValid = aht.valid;
    reading.tvocPpb = ags.tvocPpb;
    reading.agsValid = ags.valid;
    reading.agsWarming = ags.warming;
}
}

namespace environment {
void recoverI2cBus() {
    Wire.end();
    pinMode(hw::I2C_SDA, INPUT_PULLUP);
    pinMode(hw::I2C_SCL, OUTPUT);
    digitalWrite(hw::I2C_SCL, HIGH);
    delayMicroseconds(50);
    for (uint8_t i = 0; i < 9; ++i) {
        digitalWrite(hw::I2C_SCL, LOW);
        delayMicroseconds(50);
        digitalWrite(hw::I2C_SCL, HIGH);
        delayMicroseconds(50);
    }
    // Generate a clean STOP condition (SDA low -> SCL high -> SDA high).
    pinMode(hw::I2C_SDA, OUTPUT);
    digitalWrite(hw::I2C_SDA, LOW);
    delayMicroseconds(50);
    digitalWrite(hw::I2C_SCL, HIGH);
    delayMicroseconds(50);
    pinMode(hw::I2C_SDA, INPUT_PULLUP);
    delayMicroseconds(50);

    Wire.begin(hw::I2C_SDA, hw::I2C_SCL, hw::I2C_HZ);
    Wire.setTimeOut(50);
}

void begin() {
    recoverI2cBus();
    aht30::begin();
    ags10::begin();
    const uint32_t now = millis();
    busOwner = BusOwner::None;
    lastAhtStart = now - ahtPeriodMs;
    lastAgsStart = now - agsPeriodMs;
    lastBusRelease = now - busGuardGapMs;
}

void poll(uint32_t now) {
    ags10::updateWarming(now);

    if (busOwner == BusOwner::Aht) {
        if (!aht30::step(now)) {
            busOwner = BusOwner::None;
            lastBusRelease = now;
        }
    } else if (busOwner == BusOwner::Ags) {
        if (!ags10::step(now)) {
            busOwner = BusOwner::None;
            lastBusRelease = now;
        }
    }

    if (busOwner == BusOwner::None && now - lastBusRelease >= busGuardGapMs) {
        // Give the slower AGS10 priority when both are due, otherwise run AHT30 at its own faster rate.
        if (now - lastAgsStart >= agsPeriodMs) {
            lastAgsStart = now;
            busOwner = BusOwner::Ags;
            ags10::startCycle(now);
        } else if (now - lastAhtStart >= ahtPeriodMs) {
            lastAhtStart = now;
            busOwner = BusOwner::Aht;
            aht30::startCycle(now);
        }
    }

    syncReading();
}

const Reading& latest() {
    return reading;
}
}
