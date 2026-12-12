#pragma once

#include "app/run_timer.h"
#include "devices/actuators.h"
#include "devices/environment.h"

namespace automation {
struct Outputs {
    actuators::FanLevel fan;
    bool heater;
    bool ionizer;
    bool uv;
};

class Controller {
public:
    enum class UvPhase : uint8_t {
        Idle,
        Active,
        Rest
    };

    void reset(bool doorClosed);
    void doorOpened();
    Outputs update(
        const environment::Reading& reading, bool doorClosed, bool uvAllowed, uint32_t now);

    bool drying() const { return dryingActive; }
    bool cooling() const { return coolingActive; }
    bool venting() const { return tvocHigh; }
    UvPhase uvPhase() const { return uvState; }

private:
    void updateDrying(const environment::Reading& reading);
    void updateCooling(const environment::Reading& reading);
    void updateTvoc(const environment::Reading& reading);
    void updateUv(bool doorClosed, bool uvAllowed, uint32_t now);

    bool dryingActive = false;
    bool coolingActive = false;
    bool tvocHigh = false;
    UvPhase uvState = UvPhase::Idle;
    RunTimer uvTimer;
};
}
