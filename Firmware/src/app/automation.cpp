#include "app/automation.h"
#include "app/control_config.h"
#include "app/web_rules.h"

namespace automation {
void Controller::reset(bool doorClosed) {
    (void)doorClosed;
    *this = Controller{};
}

void Controller::doorOpened() {
    uvState = UvPhase::Idle;
    uvTimer.stop();
}

void Controller::updateDrying(const environment::Reading& reading) {
    const auto& rules = webRules::current();
    if (!reading.ahtValid) {
        dryingActive = false;
        return;
    }
    if (reading.humidity >= rules.humidityOn) {
        dryingActive = true;
    } else if (reading.humidity <= rules.humidityOff) {
        dryingActive = false;
    }
}

void Controller::updateCooling(const environment::Reading& reading) {
    if (!reading.ahtValid) {
        coolingActive = false;
        return;
    }
    if (reading.temperatureC >= config::TEMP_HIGH_ON_C) {
        coolingActive = true;
    } else if (reading.temperatureC <= config::TEMP_HIGH_OFF_C) {
        coolingActive = false;
    }
}

void Controller::updateTvoc(const environment::Reading& reading) {
    const auto& rules = webRules::current();
    if (!reading.agsValid || reading.tvocPpb <= rules.tvocOff) {
        tvocHigh = false;
        return;
    }
    if (reading.tvocPpb >= rules.tvocOn) {
        tvocHigh = true;
    }
}

void Controller::updateUv(bool doorClosed, bool uvAllowed, uint32_t now) {
    if (!config::AUTO_UV_ON_CLOSE || !doorClosed || !uvAllowed || config::UV_CYCLE_MS == 0) {
        uvState = UvPhase::Idle;
        uvTimer.stop();
        return;
    }
    if (uvState == UvPhase::Idle) {
        uvState = UvPhase::Active;
        uvTimer.start(now, config::UV_CYCLE_MS);
    } else if (uvState == UvPhase::Active && uvTimer.remaining(now) == 0) {
        if (config::UV_REST_MS > 0) {
            uvState = UvPhase::Rest;
            uvTimer.start(now, config::UV_REST_MS);
        } else {
            uvTimer.start(now, config::UV_CYCLE_MS);
        }
    } else if (uvState == UvPhase::Rest && uvTimer.remaining(now) == 0) {
        uvState = UvPhase::Active;
        uvTimer.start(now, config::UV_CYCLE_MS);
    }
}

Outputs Controller::update(
    const environment::Reading& reading, bool doorClosed, bool uvAllowed, uint32_t now) {
    using actuators::FanLevel;

    updateDrying(reading);
    updateCooling(reading);
    updateTvoc(reading);
    updateUv(doorClosed, uvAllowed, now);

    // Three distinct automatic fan speeds:
    // Low = drying airflow, Medium = TVOC odor venting, High = over-temperature cooling.
    FanLevel fan = FanLevel::Off;
    if (dryingActive) {
        fan = FanLevel::Low;
    }
    if (tvocHigh) {
        fan = FanLevel::Medium;
    }
    if (coolingActive) {
        fan = FanLevel::High;
    }

    const bool heater = dryingActive && !coolingActive && reading.ahtValid &&
        reading.temperatureC < config::HEATER_OFF_C;
    const bool ionizer = tvocHigh;
    const bool uv = uvState == UvPhase::Active;
    return {fan, heater, ionizer, uv};
}
}
