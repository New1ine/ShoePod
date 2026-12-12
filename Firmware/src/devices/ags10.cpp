#include "devices/ags10.h"
#include <Wire.h>
#include "devices/environment.h"
#include "hardware_config.h"

namespace {
constexpr uint8_t tvocReg = 0x00;
constexpr uint32_t writeToReadWaitMs = 35; // Datasheet requires >= 30 ms between write and read.
constexpr uint32_t warmupMs = 120000;
constexpr uint8_t maxConsecutiveFailures = 3;
constexpr uint8_t filterSize = 5;

enum class State : uint8_t {
    Idle,
    WaitRead,
};

struct MovingAverageU32 {
    uint32_t values[filterSize] = {};
    uint8_t count = 0;
    uint8_t index = 0;

    void reset() {
        count = 0;
        index = 0;
    }

    uint32_t push(uint32_t value) {
        values[index] = value;
        index = (index + 1) % filterSize;
        if (count < filterSize) {
            ++count;
        }
        uint64_t sum = 0;
        for (uint8_t i = 0; i < count; ++i) {
            sum += values[i];
        }
        return static_cast<uint32_t>(sum / count);
    }
};

ags10::Sample sample;
MovingAverageU32 tvocFilter;
State state = State::Idle;
uint32_t stateSince = 0;
uint32_t waitMs = 0;
uint8_t consecutiveFailures = 0;
char diagText[40] = "init";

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

void scanBusIntoDiag(uint8_t txErr) {
    int pos = snprintf(diagText, sizeof(diagText), "tx=%u scan:", static_cast<unsigned>(txErr));
    bool foundAny = false;
    for (uint8_t addr = 0x08; addr <= 0x77 && pos < static_cast<int>(sizeof(diagText)) - 4; ++addr) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            pos += snprintf(diagText + pos, sizeof(diagText) - pos, "%s%02X", foundAny ? "," : "", addr);
            foundAny = true;
        }
    }
    if (!foundAny && pos < static_cast<int>(sizeof(diagText)) - 5) {
        snprintf(diagText + pos, sizeof(diagText) - pos, "none");
    }
}

void recordFailure(uint32_t now) {
    ++consecutiveFailures;
    if (consecutiveFailures >= maxConsecutiveFailures) {
        sample.valid = false;
        tvocFilter.reset();
        if (consecutiveFailures % maxConsecutiveFailures == 0) {
            environment::recoverI2cBus();
        }
        if (consecutiveFailures > 240) {
            consecutiveFailures = maxConsecutiveFailures;
        }
    }
    sample.warming = !sample.valid && now < warmupMs;
    state = State::Idle;
}

void stepRead(uint32_t now) {
    uint8_t buf[5] = {};
    const uint8_t n = Wire.requestFrom(hw::AGS10_ADDRESS, static_cast<uint8_t>(5));
    for (uint8_t i = 0; i < n && i < sizeof(buf); ++i) {
        buf[i] = static_cast<uint8_t>(Wire.read());
    }
    if (n != 5) {
        snprintf(diagText, sizeof(diagText), "rx_n=%u", static_cast<unsigned>(n));
        recordFailure(now);
        return;
    }
    const uint8_t expectedCrc = crc8(buf, 4);
    if (expectedCrc != buf[4]) {
        snprintf(diagText, sizeof(diagText), "crc %02X %02X %02X %02X %02X!=%02X",
            buf[0], buf[1], buf[2], buf[3], buf[4], expectedCrc);
        recordFailure(now);
        return;
    }
    if ((buf[0] & 0x01) != 0) {
        snprintf(diagText, sizeof(diagText), "busy %02X %02X %02X %02X %02X",
            buf[0], buf[1], buf[2], buf[3], buf[4]);
        recordFailure(now);
        return;
    }
    const uint32_t tvoc = (static_cast<uint32_t>(buf[1]) << 16) |
                          (static_cast<uint32_t>(buf[2]) << 8) | buf[3];
    snprintf(diagText, sizeof(diagText), "ok %02X %02X %02X %02X", buf[0], buf[1], buf[2], buf[3]);
    sample.tvocPpb = tvocFilter.push(tvoc);
    sample.valid = true;
    sample.warming = false;
    consecutiveFailures = 0;
    state = State::Idle;
}
}

namespace ags10 {
void begin() {
    sample = {};
    tvocFilter.reset();
    consecutiveFailures = 0;
    state = State::Idle;
}

void updateWarming(uint32_t now) {
    sample.warming = !sample.valid && now < warmupMs;
}

void startCycle(uint32_t now) {
    Wire.beginTransmission(hw::AGS10_ADDRESS);
    Wire.write(tvocReg);
    const uint8_t err = Wire.endTransmission();
    if (err != 0) {
        if (consecutiveFailures == 0 || consecutiveFailures == maxConsecutiveFailures) {
            scanBusIntoDiag(err);
        }
        recordFailure(now);
        return;
    }
    state = State::WaitRead;
    stateSince = now;
    waitMs = writeToReadWaitMs;
}

bool step(uint32_t now) {
    updateWarming(now);
    if (state == State::Idle) {
        return false;
    }
    if (now - stateSince < waitMs) {
        return true;
    }
    stepRead(now);
    return state != State::Idle;
}

const Sample& latest() {
    return sample;
}

const char* debugText() {
    return diagText;
}
}
