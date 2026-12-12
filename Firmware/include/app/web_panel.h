#pragma once
#include "app/web_rules.h"
#include "devices/actuators.h"
#include "devices/environment.h"

namespace webPanel {
enum class Action { Auto, Manual, Start, Stop, Adjust, SaveRules, ResetRules };

struct Request {
    uint32_t id;
    uint32_t queuedAt;
    Action action;
    actuators::Channel channel;
    actuators::FanLevel level;
    uint32_t seconds;
    webRules::Rules rules;
};

struct Status {
    uint32_t time;
    environment::Reading reading;
    bool doorClosed;
    bool automatic;
    const char* dryPhase;
    bool cooling;
    bool venting;
    bool overTempAlarm;
    bool highTvocAlarm;
    bool highHumidityAlarm;
    actuators::FanLevel fan;
    bool outputs[actuators::COUNT];
    uint32_t timers[actuators::COUNT];
    uint32_t limits[actuators::COUNT];
    uint32_t adjustLimits[actuators::COUNT];
    const char* notices[actuators::COUNT];
};

struct Result {
    Result(int statusCode = 200, const char* message = nullptr) : status(statusCode), error(message) {}

    int status;
    const char* error;
};

constexpr uint32_t requestLifetimeMs = 1000;

void begin();
void publish(const Status& status, const webRules::Rules& rules);
bool receive(Request& request);
void reply(uint32_t id, Result result);
}
