#pragma once
#include <Arduino.h>

namespace environment {
struct Reading {
    float temperatureC = NAN;
    float humidity = NAN;
    uint32_t tvocPpb = 0;
    bool ahtValid = false;
    bool agsValid = false;
    bool agsWarming = true;
};

void begin();
void poll(uint32_t now);
void recoverI2cBus();
const Reading& latest();
}
