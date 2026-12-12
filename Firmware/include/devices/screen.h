#pragma once

#include "devices/actuators.h"
#include "devices/environment.h"

namespace screen {
enum class Page : uint8_t {
    Environment,
    Outputs
};

struct OutputStatus {
    bool on;
    const char* blocked;
};

struct View {
    Page page;
    bool automatic;
    bool doorClosed;
    actuators::Channel selected; // COUNT selects "Restore Auto".
    actuators::FanLevel fan;
    bool fanSelecting;
    actuators::FanLevel fanChoice;
    char clock[6];
    OutputStatus outputs[actuators::COUNT];
};

void begin();
void render(const View& view, const environment::Reading& reading);
actuators::Channel outputAt(uint8_t row);
}
