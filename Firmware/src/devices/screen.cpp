#include "devices/screen.h"
#include <SPI.h>
#include <U8g2lib.h>
#include "hardware_config.h"

namespace {
using actuators::Channel;
using actuators::FanLevel;

constexpr uint8_t rowHeight = 16;
constexpr uint8_t leftMargin = 3;
constexpr uint8_t rightEdge = 125;
constexpr uint32_t maxTvocPpb = 99999;

U8G2_SSD1306_128X64_NONAME_F_4W_HW_SPI oled(U8G2_R0, hw::OLED_CS, hw::OLED_DC, hw::OLED_RESET);

struct OutputRow {
    Channel channel;
    const char* title;
};

constexpr OutputRow rows[] = {
    {actuators::IONIZER, "负离子"},
    {actuators::FAN, "风扇"},
    {actuators::HEATER, "加热"},
    {actuators::UV, "紫外灯"},
};

void drawRow(uint8_t row, const char* title, const char* value, bool selected = false) {
    const uint8_t top = row * rowHeight;
    const uint8_t baseline = top + 12;
    if (selected) {
        oled.drawBox(0, top, 128, rowHeight);
        oled.setDrawColor(0);
    }
    oled.drawUTF8(leftMargin, baseline, title);
    if (value) {
        oled.drawUTF8(rightEdge - oled.getUTF8Width(value), baseline, value);
    }
    oled.setDrawColor(1);
}

const char* fanLabel(FanLevel level) {
    constexpr const char* labels[] = {"关闭", "低挡", "中挡", "高挡"};
    return labels[static_cast<uint8_t>(level)];
}

void renderEnvironment(const screen::View& view, const environment::Reading& reading) {
    drawRow(0, view.automatic ? "自动" : "手动", view.clock[0] ? view.clock : "未校时");

    if (reading.ahtValid) {
        char temperature[24];
        char humidity[24];
        snprintf(temperature, sizeof(temperature), "温 %.1f℃", reading.temperatureC);
        snprintf(humidity, sizeof(humidity), "湿 %.0f%%", reading.humidity);
        drawRow(1, temperature, humidity);
    } else {
        drawRow(1, "温湿度", "无数据");
    }

    if (!reading.agsValid) {
        drawRow(2, "异味", reading.agsWarming ? "预热中" : "无数据");
    } else if (reading.tvocPpb > maxTvocPpb) {
        drawRow(2, "异味", "超量程");
    } else {
        char value[24];
        snprintf(value, sizeof(value), "%lu ppb", static_cast<unsigned long>(reading.tvocPpb));
        drawRow(2, "异味", value);
    }
    drawRow(3, "柜门", view.doorClosed ? "已关闭" : "已打开");
}

void drawOutputRow(const screen::View& view, const OutputRow& row, uint8_t line) {
    if (row.channel == actuators::FAN && view.fanSelecting) {
        // Move the inverted cursor strictly to the right-hand speed picker so editing mode is unmistakable.
        const uint8_t top = line * rowHeight;
        const uint8_t baseline = top + 12;
        char choice[24];
        snprintf(choice, sizeof(choice), "< %s >", fanLabel(view.fanChoice));
        const uint8_t textWidth = oled.getUTF8Width(choice);
        const uint8_t pad = 4;
        const uint8_t boxX = rightEdge > textWidth + pad ? rightEdge - textWidth - pad : 0;
        oled.setDrawColor(1);
        oled.drawUTF8(leftMargin, baseline, "风扇");
        oled.drawBox(boxX, top, 128 - boxX, rowHeight);
        oled.setDrawColor(0);
        oled.drawUTF8(rightEdge - textWidth, baseline, choice);
        oled.setDrawColor(1);
        return;
    }
    const auto& status = view.outputs[row.channel];
    const bool selected = view.selected == row.channel;
    const char* label = status.blocked ? status.blocked : "关闭";
    if (status.on) {
        label = row.channel == actuators::FAN ? fanLabel(view.fan) : "运行";
    }
    drawRow(line, row.title, label, selected);
}

void renderOutputs(const screen::View& view) {
    const bool showRestore = !view.automatic && view.selected != rows[actuators::COUNT - 1].channel;
    uint8_t line = 0;
    if (showRestore) {
        const bool selected = view.selected == actuators::COUNT;
        drawRow(line++, "恢复自动", nullptr, selected);
    }
    for (uint8_t row = 0; line < actuators::COUNT; ++row, ++line) {
        drawOutputRow(view, rows[row], line);
    }
}
}

namespace screen {
void begin() {
    SPI.begin(hw::OLED_SCK, -1, hw::OLED_MOSI, hw::OLED_CS);
    oled.begin();
    // ESP32 maps a negative MISO to the default GPIO19. The OLED only writes.
    spiDetachMISO(SPI.bus(), -1);
    oled.setFont(u8g2_font_wqy12_t_gb2312a);
}

void render(const View& view, const environment::Reading& reading) {
    oled.clearBuffer();
    if (view.page == Page::Environment) {
        renderEnvironment(view, reading);
    } else {
        renderOutputs(view);
    }
    oled.sendBuffer();
}

actuators::Channel outputAt(uint8_t row) {
    return rows[row].channel;
}
}
