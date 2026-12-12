#include "devices/aht30.h"
#include <Wire.h>
#include <math.h>
#include "hardware_config.h"

namespace {
constexpr uint8_t i2cAddr = 0x38;
constexpr uint8_t cmdSoftReset = 0xBA;
constexpr uint8_t cmdInitAht2x = 0xBE; // AHT20 / AHT21 / AHT30
constexpr uint8_t cmdInitAht10 = 0xE1; // AHT10 fallback
constexpr uint8_t cmdMeasure = 0xAC;

constexpr uint32_t resetWaitMs = 40;
constexpr uint32_t initWaitMs = 15;
constexpr uint32_t measureWaitMs = 80;
constexpr uint32_t busyPollWaitMs = 10;
constexpr uint8_t maxBusyRetries = 10;
constexpr uint8_t filterSize = 5;

enum class State : uint8_t {
    Idle,
    NeedInit,
    WaitReset,
    WaitInit,
    Measuring,
};

struct MovingAverage {
    float values[filterSize] = {};
    uint8_t count = 0;
    uint8_t index = 0;

    void reset() {
        count = 0;
        index = 0;
    }

    float push(float value) {
        values[index] = value;
        index = (index + 1) % filterSize;
        if (count < filterSize) {
            ++count;
        }
        float sum = 0.0f;
        for (uint8_t i = 0; i < count; ++i) {
            sum += values[i];
        }
        return sum / static_cast<float>(count);
    }
};

aht30::Sample sample;
MovingAverage tempFilter, humidityFilter;
State state = State::Idle;
bool initialized = false;
uint32_t stateSince = 0;
uint32_t waitMs = 0;
uint8_t initCmdIndex = 0;
uint8_t busyRetries = 0;
uint8_t crcRetries = 0;

uint8_t crc8(const uint8_t* data, uint8_t len) {
    uint8_t crc = 0xFF;
    while (len--) {
        crc ^= *data++;
        for (uint8_t i = 0; i < 8; ++i) {
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x31)
                               : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

bool readStatus(uint8_t& status) {
    if (Wire.requestFrom(i2cAddr, static_cast<uint8_t>(1)) != 1) {
        return false;
    }
    status = static_cast<uint8_t>(Wire.read());
    return true;
}

bool sendInitCommand(uint8_t cmd) {
    Wire.beginTransmission(i2cAddr);
    Wire.write(cmd);
    Wire.write(static_cast<uint8_t>(0x08));
    Wire.write(static_cast<uint8_t>(0x00));
    return Wire.endTransmission() == 0;
}

void enter(State next, uint32_t now, uint32_t delayMs) {
    state = next;
    stateSince = now;
    waitMs = delayMs;
}

void fail() {
    sample.valid = false;
    initialized = false;
    tempFilter.reset();
    humidityFilter.reset();
    crcRetries = 0;
    state = State::Idle;
}

void startMeasurement(uint32_t now) {
    Wire.beginTransmission(i2cAddr);
    Wire.write(cmdMeasure);
    Wire.write(static_cast<uint8_t>(0x33));
    Wire.write(static_cast<uint8_t>(0x00));
    if (Wire.endTransmission() != 0) {
        fail();
        return;
    }
    busyRetries = 0;
    enter(State::Measuring, now, measureWaitMs);
}

void stepNeedInit(uint32_t now) {
    Wire.beginTransmission(i2cAddr);
    Wire.write(cmdSoftReset);
    if (Wire.endTransmission() != 0) {
        fail();
        return;
    }
    initCmdIndex = 0;
    enter(State::WaitReset, now, resetWaitMs);
}

void stepCheckCalibration(uint32_t now) {
    uint8_t status = 0;
    if (!readStatus(status)) {
        fail();
        return;
    }
    if (status & 0x08) {
        initialized = true;
        crcRetries = 0;
        startMeasurement(now);
        return;
    }
    static constexpr uint8_t initCmds[2] = {cmdInitAht2x, cmdInitAht10};
    if (initCmdIndex < 2) {
        if (!sendInitCommand(initCmds[initCmdIndex++])) {
            fail();
            return;
        }
        enter(State::WaitInit, now, initWaitMs);
        return;
    }
    fail();
}

void stepReadMeasurement(uint32_t now) {
    uint8_t buf[7] = {};
    const uint8_t n = Wire.requestFrom(i2cAddr, static_cast<uint8_t>(7));
    for (uint8_t i = 0; i < n && i < sizeof(buf); ++i) {
        buf[i] = static_cast<uint8_t>(Wire.read());
    }
    if (n < 6 || (buf[0] & 0x80)) {
        if (busyRetries < maxBusyRetries) {
            ++busyRetries;
            enter(State::Measuring, now, busyPollWaitMs);
            return;
        }
        fail();
        return;
    }
    if (n >= 7 && buf[6] != 0x00 && buf[6] != 0xFF && crc8(buf, 6) != buf[6]) {
        if (crcRetries == 0) {
            ++crcRetries;
            startMeasurement(now);
            return;
        }
        fail();
        return;
    }

    const uint32_t rawHumidity =
        (static_cast<uint32_t>(buf[1]) << 12) | (static_cast<uint32_t>(buf[2]) << 4) | (buf[3] >> 4);
    const uint32_t rawTemp =
        (static_cast<uint32_t>(buf[3] & 0x0F) << 16) | (static_cast<uint32_t>(buf[4]) << 8) | buf[5];
    float humidity = rawHumidity * 100.0f / 1048576.0f;
    const float temperature = rawTemp * 200.0f / 1048576.0f - 50.0f;
    if (humidity > 100.0f) {
        humidity = 100.0f;
    }
    if (isnan(temperature) || isnan(humidity)) {
        fail();
        return;
    }
    sample.temperatureC = tempFilter.push(temperature);
    sample.humidity = humidityFilter.push(humidity);
    sample.valid = true;
    crcRetries = 0;
    state = State::Idle;
}
}

namespace aht30 {
void begin() {
    sample = {};
    tempFilter.reset();
    humidityFilter.reset();
    initialized = false;
    crcRetries = 0;
    state = State::Idle;
}

void startCycle(uint32_t now) {
    crcRetries = 0;
    if (!initialized) {
        enter(State::NeedInit, now, 0);
    } else {
        startMeasurement(now);
    }
}

bool step(uint32_t now) {
    if (state == State::Idle) {
        return false;
    }
    if (now - stateSince < waitMs) {
        return true;
    }
    switch (state) {
    case State::Idle:
        return false;
    case State::NeedInit:
        stepNeedInit(now);
        break;
    case State::WaitReset:
    case State::WaitInit:
        stepCheckCalibration(now);
        break;
    case State::Measuring:
        stepReadMeasurement(now);
        break;
    }
    return state != State::Idle;
}

const Sample& latest() {
    return sample;
}
}
