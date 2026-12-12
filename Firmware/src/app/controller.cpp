#include "app/controller.h"
#include <Arduino.h>
#include "app/automation.h"
#include "app/control_config.h"
#include "app/network_clock.h"
#include "app/ota.h"
#include "app/run_timer.h"
#include "app/web_history.h"
#include "app/web_panel.h"
#include "devices/actuators.h"
#include "devices/buttons.h"
#include "devices/buzzer.h"
#include "devices/door.h"
#include "devices/environment.h"
#include "devices/screen.h"
#include "hardware_config.h"

namespace {
using actuators::Channel;
using actuators::FanLevel;
using screen::Page;

constexpr uint32_t manualDuration[] = {
    config::MANUAL_FAN_MS,
    config::MANUAL_HEATER_MS,
    config::UV_CYCLE_MS,
    config::MANUAL_IONIZER_MS,
};
static_assert(sizeof(manualDuration) / sizeof(manualDuration[0]) == actuators::COUNT,
    "Every output needs a manual duration");

struct Message {
    const char* serial;
    const char* display;
};

constexpr Message disabled = {"DISABLED", "未启用"};
constexpr Message uvLocked = {"LOCKED", "门未关稳"};
constexpr Message fanFault = {"FAN ERROR", "风扇故障"};
constexpr Message heatSensorFault = {"HEAT SENSOR", "温湿度无数据"};
constexpr Message heatLimit = {"TEMP LIMIT", "温度过高"};
constexpr Message fanRequired = {"FAN REQUIRED", "加热进行中，需要保持送风"};

automation::Controller automaticControl;
RunTimer manualRuns[actuators::COUNT];
const char* outputNotices[actuators::COUNT]{};
bool automatic = false;
bool redraw = true;
bool fanSelecting = false;
FanLevel fanChoice = FanLevel::Medium;
FanLevel manualFanLevel = FanLevel::Medium;
Page page = Page::Environment;
uint8_t selectedRow = actuators::COUNT; // The "Restore Auto" row.
uint32_t lastDisplay = 0;
bool prevOverTemp = false;
bool prevHighTvoc = false;

void setMode(bool enabled) {
    if (automatic == enabled) {
        return;
    }
    actuators::allOff();
    for (uint8_t i = 0; i < actuators::COUNT; ++i) {
        manualRuns[i].stop();
        outputNotices[i] = nullptr;
    }
    automaticControl.reset(door::isClosed());
    automatic = enabled;
    fanSelecting = false;
    if (automatic && selectedRow == actuators::COUNT) {
        selectedRow = 0;
    }
    redraw = true;
}

const Message* uvBlocked() {
    if (!hw::UV_ENABLED || config::UV_CYCLE_MS == 0) {
        return &disabled;
    }
    return door::uvAllowed() ? nullptr : &uvLocked;
}

const Message* manualStartBlocked(Channel channel) {
    if (channel == actuators::UV) {
        return uvBlocked();
    }
    if ((channel == actuators::FAN || channel == actuators::HEATER) && !actuators::fanAvailable()) {
        return &fanFault;
    }
    if (channel == actuators::HEATER) {
        const auto& reading = environment::latest();
        if (!reading.ahtValid) {
            return &heatSensorFault;
        }
        if (reading.temperatureC >= config::HEATER_OFF_C) {
            return &heatLimit;
        }
    }
    return manualDuration[channel] ? nullptr : &disabled;
}

const Message* changeManual(Channel channel, bool on, uint32_t now, uint32_t duration, FanLevel level) {
    if (!automatic && channel == actuators::FAN && !on &&
        manualRuns[actuators::HEATER].remaining(now)) {
        return &fanRequired;
    }
    const Message* blocked = on ? manualStartBlocked(channel) : nullptr;
    if (blocked) {
        return blocked;
    }

    setMode(false);
    auto& run = manualRuns[channel];
    if (!on) {
        if (run.active()) {
            outputNotices[channel] = "已手动停止";
        }
        run.stop();
    } else if (!run.remaining(now)) {
        if (channel == actuators::FAN) {
            manualFanLevel = level;
        }
        run.start(now, duration);
        outputNotices[channel] = nullptr;
    }
    redraw = true;
    return nullptr;
}

bool requestManual(Channel channel, bool on, uint32_t now) {
    const Message* error = changeManual(channel, on, now, manualDuration[channel], FanLevel::Medium);
    return error == nullptr;
}

void applyOutputs(const automation::Outputs& outputs) {
    const bool heaterWasOn = actuators::isOn(actuators::HEATER);
    if (!outputs.heater) {
        actuators::set(actuators::HEATER, false);
    }
    actuators::set(actuators::UV, outputs.uv);
    const bool fanSet = actuators::setFan(outputs.fan);
    if (outputs.heater) {
        actuators::set(actuators::HEATER, fanSet && actuators::isOn(actuators::FAN));
    }
    actuators::set(actuators::IONIZER, outputs.ionizer);
    if (actuators::isOn(actuators::HEATER)) {
        outputNotices[actuators::HEATER] = nullptr;
    } else if (automatic && heaterWasOn) {
        const Message* blocked = manualStartBlocked(actuators::HEATER);
        outputNotices[actuators::HEATER] = blocked ? blocked->display : nullptr;
    }
    if (actuators::isOn(actuators::UV)) {
        outputNotices[actuators::UV] = nullptr;
    }
}

void applyManual(uint32_t now) {
    for (uint8_t i = 0; i < actuators::COUNT; ++i) {
        auto& run = manualRuns[i];
        if (run.active() && run.remaining(now) == 0) {
            run.stop();
            outputNotices[i] = "已到时停止";
        }
    }
    if (manualRuns[actuators::HEATER].remaining(now)) {
        const Message* blocked = manualStartBlocked(actuators::HEATER);
        if (blocked) {
            manualRuns[actuators::HEATER].stop();
            outputNotices[actuators::HEATER] = blocked->display;
            redraw = true;
        }
    }
    if (manualRuns[actuators::UV].active() && uvBlocked()) {
        manualRuns[actuators::UV].stop();
        outputNotices[actuators::UV] = uvLocked.display;
    }

    const bool heat = manualRuns[actuators::HEATER].remaining(now) != 0;
    FanLevel fan = heat ? FanLevel::Low : FanLevel::Off;
    if (manualRuns[actuators::FAN].remaining(now)) {
        fan = manualFanLevel;
    }
    applyOutputs(
        {fan, heat, manualRuns[actuators::IONIZER].remaining(now) != 0,
            manualRuns[actuators::UV].remaining(now) != 0});
}

void checkDoor() {
    const bool opened = door::poll();
    if (opened || !door::rawIsClosed()) {
        if (manualRuns[actuators::UV].active() || actuators::isOn(actuators::UV)) {
            outputNotices[actuators::UV] = "柜门打开，紫外灯已停止";
        }
        manualRuns[actuators::UV].stop();
        actuators::set(actuators::UV, false);
    }
    if (opened) {
        // A door event can occur before the next automatic update.
        automaticControl.doorOpened();
        buzzer::beep(150);
        redraw = true;
    }
}

void checkAlarms() {
    const auto& reading = environment::latest();
    const auto& rules = webRules::current();
    const bool overTemp = reading.ahtValid && reading.temperatureC >= config::TEMP_HIGH_ON_C;
    const bool highTvoc = reading.agsValid && reading.tvocPpb >= rules.tvocOn;
    if ((overTemp && !prevOverTemp) || (highTvoc && !prevHighTvoc)) {
        buzzer::beep(120);
    }
    prevOverTemp = overTemp;
    prevHighTvoc = highTvoc;
}

void render() {
    screen::View view{};
    view.automatic = automatic;
    view.page = page;
    view.doorClosed = door::isClosed();
    view.selected =
        selectedRow == actuators::COUNT ? actuators::COUNT : screen::outputAt(selectedRow);
    view.fan = actuators::fanLevel();
    view.fanSelecting = fanSelecting;
    view.fanChoice = fanChoice;
    if (page == Page::Environment) {
        networkClock::format(view.clock);
    }
    for (uint8_t i = 0; i < actuators::COUNT; ++i) {
        const auto channel = static_cast<Channel>(i);
        const bool on = actuators::isOn(channel);
        const Message* blocked = on ? nullptr : manualStartBlocked(channel);
        view.outputs[i] = {on, blocked ? blocked->display : nullptr};
    }
    screen::render(view, environment::latest());
}

void handleFanSelection(uint8_t events, uint32_t now) {
    if (events & buttons::MODE) {
        fanSelecting = false;
    } else if (events & buttons::SELECT) {
        constexpr uint8_t levelCount = static_cast<uint8_t>(FanLevel::High) + 1;
        fanChoice = static_cast<FanLevel>((static_cast<uint8_t>(fanChoice) + 1) % levelCount);
    } else if (events & buttons::TOGGLE) {
        if (!requestManual(actuators::FAN, fanChoice != FanLevel::Off, now)) {
            buzzer::beep(150);
            return;
        }
        manualFanLevel = fanChoice;
        fanSelecting = false;
    } else {
        return;
    }
    redraw = true;
    buzzer::beep();
}

void pollButtons(uint32_t now) {
    const uint8_t events = buttons::poll(now);
    if (fanSelecting) {
        handleFanSelection(events, now);
        return;
    }
    if (events & buttons::MODE) {
        page = page == Page::Environment ? Page::Outputs : Page::Environment;
    } else if (page == Page::Outputs && (events & buttons::SELECT)) {
        const uint8_t rowCount = actuators::COUNT + (automatic ? 0 : 1);
        selectedRow = (selectedRow + 1) % rowCount;
    } else if (page == Page::Outputs && (events & buttons::TOGGLE)) {
        if (selectedRow == actuators::COUNT) {
            setMode(true);
        } else {
            const Channel channel = screen::outputAt(selectedRow);
            if (channel == actuators::FAN && hw::FAN_PWM_ENABLED) {
                fanChoice = actuators::isOn(channel) ? actuators::fanLevel() : FanLevel::Medium;
                fanSelecting = true;
            } else if (!requestManual(channel, !actuators::isOn(channel), now)) {
                buzzer::beep(150);
                return;
            }
        }
    } else {
        return;
    }
    redraw = true;
    buzzer::beep();
}

uint32_t runLimit(Channel channel) {
    return channel == actuators::UV && !hw::UV_ENABLED ? 0 : manualDuration[channel];
}

webPanel::Result handleWebRequest(const webPanel::Request& request, uint32_t now) {
    using webPanel::Action;
    if (now - request.queuedAt >= webPanel::requestLifetimeMs) {
        return {503, "请求已过期，请刷新状态后重试"};
    }
    switch (request.action) {
    case Action::Auto:
    case Action::Manual:
        setMode(request.action == Action::Auto);
        return {};
    case Action::SaveRules:
        return webRules::save(request.rules) ? webPanel::Result{} :
            webPanel::Result{503, "阈值保存失败，设备仍使用原设置"};
    case Action::ResetRules:
        return webRules::reset() ? webPanel::Result{} : webPanel::Result{503, "恢复默认值失败"};
    case Action::Start:
    case Action::Stop:
    case Action::Adjust:
        break;
    }

    const Channel channel = request.channel;
    const uint32_t limit = runLimit(channel);
    auto& run = manualRuns[channel];
    const bool start = request.action == Action::Start;
    const bool stop = request.action == Action::Stop;
    if (!start && automatic) {
        return {409, "请先切换到手动模式"};
    }
    if (start && run.remaining(now)) {
        return {409, "该设备正在定时运行，可调整剩余时间或先停止"};
    }
    if (!stop) {
        if (const Message* blocked = manualStartBlocked(channel)) {
            return {409, blocked->display};
        }
        if (request.seconds > limit / 1000) {
            return {400, "输入时长超过该设备的运行上限"};
        }
    }
    const uint32_t duration = request.seconds * 1000;
    if (request.action == Action::Adjust) {
        if (!run.remaining(now)) {
            return {409, "当前没有可调整的手动计时"};
        }
        if (!run.adjust(now, duration, limit)) {
            return {400, "调整后的总时长超过本次运行上限"};
        }
        return {};
    }
    if (const Message* error = changeManual(channel, start, now, duration, request.level)) {
        return {409, error->display};
    }
    return {};
}

const char* dryPhase() {
    return automaticControl.drying() ? "drying" : "idle";
}

void recordEvents(const webPanel::Status& status) {
    using Event = webHistory::Event;
    constexpr uint8_t channels = actuators::COUNT;
    constexpr Event startCodes[] = {Event::FanOn, Event::HeaterOn, Event::UvOn, Event::IonizerOn};
    constexpr Event stopCodes[] = {Event::FanOff, Event::HeaterOff, Event::UvOff, Event::IonizerOff};
    static_assert(sizeof(startCodes) / sizeof(startCodes[0]) == channels, "Every output needs an event code");
    struct Flags {
        bool doorClosed;
        bool automatic;
        bool drying;
        bool venting;
        bool outputs[channels];
    };
    const Flags current{status.doorClosed, status.automatic,
        automatic && automaticControl.drying(),
        status.venting, {status.outputs[0], status.outputs[1], status.outputs[2], status.outputs[3]}};
    static Flags previous = current;
    const uint32_t time = status.time;
    const auto change = [time](bool before, bool after, Event on, Event off) {
        if (before != after) {
            webHistory::event(time, after ? on : off);
        }
    };
    change(previous.doorClosed, current.doorClosed, Event::DoorClosed, Event::DoorOpen);
    change(previous.automatic, current.automatic, Event::ModeAuto, Event::ModeManual);
    change(previous.drying, current.drying, Event::DryStart, Event::DryStop);
    change(previous.venting, current.venting, Event::VentStart, Event::VentStop);
    for (uint8_t i = 0; i < channels; ++i) {
        change(previous.outputs[i], current.outputs[i], startCodes[i], stopCodes[i]);
    }
    previous = current;
}

void publishWebStatus(uint32_t now) {
    webPanel::Status current{};
    const auto& reading = environment::latest();
    const auto& rules = webRules::current();
    current.time = networkClock::epoch();
    current.reading = reading;
    current.doorClosed = door::isClosed();
    current.automatic = automatic;
    current.dryPhase = dryPhase();
    current.cooling = automatic && automaticControl.cooling();
    current.venting = automatic && automaticControl.venting();
    current.overTempAlarm =
        (automatic && automaticControl.cooling()) ||
        (reading.ahtValid && reading.temperatureC >= config::TEMP_HIGH_ON_C);
    current.highTvocAlarm =
        (automatic && automaticControl.venting()) ||
        (reading.agsValid && reading.tvocPpb >= rules.tvocOn);
    current.highHumidityAlarm =
        (automatic && automaticControl.drying()) ||
        (reading.ahtValid && reading.humidity >= rules.humidityOn);
    current.fan = actuators::fanLevel();
    for (uint8_t i = 0; i < actuators::COUNT; ++i) {
        const auto channel = static_cast<Channel>(i);
        const uint32_t limit = runLimit(channel);
        current.outputs[i] = actuators::isOn(channel);
        current.timers[i] = (manualRuns[i].remaining(now) + 999) / 1000;
        current.limits[i] = limit / 1000;
        current.adjustLimits[i] = manualRuns[i].adjustLimit(now, limit) / 1000;
        current.notices[i] = outputNotices[i];
    }
    recordEvents(current);
    webHistory::sample(current.time, current.reading);
    webPanel::publish(current, rules);
}
}

namespace app {
void begin() {
    actuators::begin();
    buzzer::begin();
    buttons::begin();
    environment::begin();
    screen::begin();
    door::begin();
    webRules::begin();
    publishWebStatus(millis());
    networkClock::begin();
    ota::begin();
    webPanel::begin();
}

void tick() {
    ota::poll();
    if (ota::active()) {
        actuators::allOff();
        buzzer::off();
        delay(1);
        return;
    }
    checkDoor();
    environment::poll(millis());
    checkDoor();
    checkAlarms();
    const uint32_t eventTime = millis();
    if (!automatic) {
        applyManual(eventTime);
    }
    pollButtons(eventTime);

    webPanel::Request request{};
    const bool received = webPanel::receive(request);
    const webPanel::Result result = received ? handleWebRequest(request, millis()) : webPanel::Result{};
    const uint32_t now = millis();
    if (automatic) {
        applyOutputs(automaticControl.update(
            environment::latest(), door::isClosed(), door::uvAllowed(), now));
    } else {
        applyManual(now);
    }
    publishWebStatus(now);
    if (received) {
        webPanel::reply(request.id, result);
    }

    if (redraw || now - lastDisplay >= config::DISPLAY_PERIOD_MS) {
        redraw = false;
        lastDisplay = now;
        render();
    }
    networkClock::poll();
    actuators::poll(millis());
    buzzer::poll(millis());
    delay(1);
}
}
