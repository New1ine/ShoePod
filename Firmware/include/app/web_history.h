#pragma once

#include <stdint.h>

class Print;

namespace environment {
struct Reading;
}

namespace webHistory {
enum class Event : uint8_t {
    DoorOpen = 1,
    DoorClosed,
    DryStart,
    DryStop,
    VentStart,
    VentStop,
    ModeAuto,
    ModeManual,
    FanOn,
    FanOff,
    HeaterOn,
    HeaterOff,
    IonizerOn,
    IonizerOff,
    UvOn,
    UvOff,
};

void begin(bool filesystemReady);
void sample(uint32_t epoch, const environment::Reading& reading);
void event(uint32_t epoch, Event kind);
void writeJson(Print& output, uint32_t now);
}
