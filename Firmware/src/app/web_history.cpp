#include "app/web_history.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <memory>
#include <new>

#include "devices/environment.h"

namespace {
constexpr uint32_t sampleInterval = 60;
constexpr uint32_t hourSeconds = 3600;
constexpr uint32_t historySeconds = 24 * hourSeconds;
constexpr size_t slotCount = 25;
constexpr size_t maxEventsPerHour = 240;
constexpr size_t maxRecordsPerHour = hourSeconds / sampleInterval + maxEventsPerHour;
constexpr uint8_t temperatureValid = 1 << 0;
constexpr uint8_t humidityValid = 1 << 1;
constexpr uint8_t tvocValid = 1 << 2;
constexpr uint8_t sampleKind = 0;

// The v1 files contain fixed-width records written by the ESP32.
struct Record {
    uint32_t epoch;
    uint32_t tvoc;
    int16_t temperature;
    int16_t humidity;
    uint8_t kind;
    uint8_t flags;
    uint16_t reserved;
};
static_assert(sizeof(Record) == 16, "Unexpected history record layout");

constexpr const char* eventCodes[] = {
    "door_open", "door_closed", "dry_start", "dry_stop", "vent_start", "vent_stop",
    "mode_auto", "mode_manual", "fan_on", "fan_off", "heater_on", "heater_off",
    "ionizer_on", "ionizer_off", "uv_on", "uv_off",
};
constexpr size_t eventKindCount = sizeof(eventCodes) / sizeof(eventCodes[0]);
static_assert(eventKindCount == static_cast<uint8_t>(webHistory::Event::UvOff),
              "Every event requires a JSON code");

struct WriteSlot {
    uint32_t hour = UINT32_MAX;
    uint32_t previousSample = 0;
    uint32_t previousEvent = 0;
    size_t records = 0;
    size_t events = 0;
    bool incompleteTail = false;
};

QueueHandle_t writerQueue = nullptr;
SemaphoreHandle_t filesystemMutex = nullptr;
uint32_t queuedSample = 0;
WriteSlot slot;

void slotPath(char (&path)[24], uint32_t hour) {
    snprintf(path, sizeof(path), "/history-v1-%02u.bin", static_cast<unsigned>(hour % slotCount));
}

bool belongsToHour(const Record& record, uint32_t hour) {
    return record.epoch != 0 && record.epoch / hourSeconds == hour &&
           (record.kind == sampleKind ? record.epoch % sampleInterval == 0 :
                                        record.kind <= eventKindCount);
}

void countRecord(const Record& record) {
    ++slot.records;
    if (record.kind == sampleKind) {
        slot.previousSample = record.epoch;
    } else {
        ++slot.events;
        slot.previousEvent = record.epoch;
    }
}

void loadWriteSlot(const char* path, uint32_t hour) {
    slot = WriteSlot{};
    slot.hour = hour;
    if (!LittleFS.exists(path)) {
        return;
    }
    File file = LittleFS.open(path, FILE_READ);
    if (!file) {
        return;
    }
    Record record{};
    while (slot.records < maxRecordsPerHour &&
           file.read(reinterpret_cast<uint8_t*>(&record), sizeof(record)) == sizeof(record) &&
           belongsToHour(record, hour)) {
        countRecord(record);
    }
    slot.incompleteTail = file.size() != slot.records * sizeof(Record);
}

void appendRecord(const Record& record) {
    const uint32_t hour = record.epoch / hourSeconds;
    char path[24];
    slotPath(path, hour);
    if (slot.hour != hour) {
        loadWriteSlot(path, hour);
    }
    if (slot.records >= maxRecordsPerHour ||
        (record.kind == sampleKind ? record.epoch <= slot.previousSample :
                                     slot.events >= maxEventsPerHour || record.epoch < slot.previousEvent)) {
        return;
    }

    // Overwrite an incomplete trailing record, or reuse the slot for a new hour.
    const char* mode = slot.records == 0 ? FILE_WRITE : (slot.incompleteTail ? "r+" : FILE_APPEND);
    File file = LittleFS.open(path, mode);
    if (!file || (slot.incompleteTail && slot.records != 0 && !file.seek(slot.records * sizeof(Record))) ||
        file.write(reinterpret_cast<const uint8_t*>(&record), sizeof(record)) != sizeof(record)) {
        slot.hour = UINT32_MAX;
        return;
    }
    file.close();
    countRecord(record);
    slot.incompleteTail = false;
}

void historyWriter(void*) {
    Record record{};
    for (;;) {
        if (xQueueReceive(writerQueue, &record, portMAX_DELAY) == pdTRUE) {
            xSemaphoreTake(filesystemMutex, portMAX_DELAY);
            appendRecord(record);
            xSemaphoreGive(filesystemMutex);
        }
    }
}

size_t readHour(uint32_t hour, Record* records) {
    char path[24];
    slotPath(path, hour);
    size_t bytes = 0;
    xSemaphoreTake(filesystemMutex, portMAX_DELAY);
    if (LittleFS.exists(path)) {
        File file = LittleFS.open(path, FILE_READ);
        if (file) {
            bytes = file.read(reinterpret_cast<uint8_t*>(records), maxRecordsPerHour * sizeof(Record));
        }
    }
    xSemaphoreGive(filesystemMutex);
    return bytes / sizeof(Record);
}

void printDecimal(Print& output, bool valid, int16_t tenths) {
    if (valid) {
        output.print(static_cast<double>(tenths) / 10, 1);
    } else {
        output.print(F("null"));
    }
}

void printRecord(Print& output, const Record& record) {
    output.write('[');
    output.print(record.epoch);
    output.write(',');
    if (record.kind == sampleKind) {
        printDecimal(output, record.flags & temperatureValid, record.temperature);
        output.write(',');
        printDecimal(output, record.flags & humidityValid, record.humidity);
        output.write(',');
        if (record.flags & tvocValid) {
            output.print(record.tvoc);
        } else {
            output.print(F("null"));
        }
    } else {
        output.write('"');
        output.print(eventCodes[record.kind - 1]);
        output.write('"');
    }
    output.write(']');
}

void writeSeries(Print& output, Record* records, uint32_t now, bool isSample) {
    if (!records) {
        return;
    }
    const uint32_t start = now > historySeconds ? now - historySeconds : 0;
    bool first = true;
    for (uint32_t hour = start / hourSeconds; hour <= now / hourSeconds; ++hour) {
        const size_t count = readHour(hour, records);
        for (size_t index = 0; index < count && belongsToHour(records[index], hour); ++index) {
            const Record& record = records[index];
            if ((record.kind == sampleKind) != isSample || record.epoch <= start || record.epoch > now) {
                continue;
            }
            if (!first) {
                output.write(',');
            }
            printRecord(output, record);
            first = false;
        }
    }
}
}

namespace webHistory {
void begin(bool filesystemReady) {
    if (!filesystemReady || writerQueue) {
        return;
    }
    filesystemMutex = xSemaphoreCreateMutex();
    writerQueue = xQueueCreate(32, sizeof(Record));
    if (filesystemMutex && writerQueue &&
        xTaskCreate(historyWriter, "shoe-history", 4096, nullptr, 1, nullptr) == pdPASS) {
        return;
    }
    if (writerQueue) {
        vQueueDelete(writerQueue);
        writerQueue = nullptr;
    }
    if (filesystemMutex) {
        vSemaphoreDelete(filesystemMutex);
        filesystemMutex = nullptr;
    }
    Serial.println(F("History: could not start flash writer."));
}

void sample(uint32_t epoch, const environment::Reading& reading) {
    const uint32_t minute = epoch - epoch % sampleInterval;
    if (!writerQueue || minute == 0 || minute == queuedSample) {
        return;
    }
    Record record{};
    record.epoch = minute;
    if (reading.ahtValid && isfinite(reading.temperatureC) &&
        reading.temperatureC >= -3276 && reading.temperatureC <= 3276) {
        record.flags |= temperatureValid;
        record.temperature = static_cast<int16_t>(lroundf(reading.temperatureC * 10));
    }
    if (reading.ahtValid && isfinite(reading.humidity) && reading.humidity >= 0 && reading.humidity <= 100) {
        record.flags |= humidityValid;
        record.humidity = static_cast<int16_t>(lroundf(reading.humidity * 10));
    }
    if (reading.agsValid && !reading.agsWarming) {
        record.flags |= tvocValid;
        record.tvoc = reading.tvocPpb;
    }
    if (xQueueSend(writerQueue, &record, 0) == pdTRUE) {
        queuedSample = minute;
    }
}

void event(uint32_t epoch, Event kind) {
    if (writerQueue && epoch != 0) {
        Record record{};
        record.epoch = epoch;
        record.kind = static_cast<uint8_t>(kind);
        xQueueSend(writerQueue, &record, 0);
    }
}

void writeJson(Print& output, uint32_t now) {
    const std::unique_ptr<Record[]> records(writerQueue && now ? new (std::nothrow) Record[maxRecordsPerHour] : nullptr);
    output.print(F("{\"now\":"));
    output.print(now);
    output.print(F(",\"available\":"));
    output.print(writerQueue && (!now || records) ? F("true") : F("false"));
    output.print(F(",\"interval\":"));
    output.print(sampleInterval);
    output.print(F(",\"samples\":["));
    writeSeries(output, records.get(), now, true);
    output.print(F("],\"events\":["));
    writeSeries(output, records.get(), now, false);
    output.print(F("]}"));
}
}
