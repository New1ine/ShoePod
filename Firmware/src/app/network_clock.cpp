#include "app/network_clock.h"
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>

#if __has_include("wifi_credentials.h")
#include "wifi_credentials.h"
#else
constexpr char SHOEPOD_WIFI_SSID[] = "TP-LINK_531E";
constexpr char SHOEPOD_WIFI_PASSWORD[] = "ZKZ123456";
#endif

namespace {
constexpr char timeZone[] = "CST-8";
constexpr char timeServer[] = "pool.ntp.org";
constexpr time_t earliestValidTime = 1704067200; // 2024-01-01 UTC
constexpr uint32_t reconnectIntervalMs = 15000;
const bool wifiConfigured = SHOEPOD_WIFI_SSID[0] != '\0';

wl_status_t previousStatus = WL_IDLE_STATUS;
bool clockReported = false;
uint32_t lastConnectAttemptMs = 0;

bool validTime(time_t now) {
    return now >= earliestValidTime;
}

void updateConnection(wl_status_t status) {
    if (status == previousStatus) {
        return;
    }

    if (status == WL_CONNECTED) {
        Serial.println("Wi-Fi: connected. SNTP: requesting time.");
        configTzTime(timeZone, timeServer);
    } else if (status == WL_NO_SSID_AVAIL) {
        Serial.println("Wi-Fi: network not found. Check the 2.4 GHz SSID.");
    } else if (status == WL_CONNECT_FAILED) {
        Serial.println("Wi-Fi: connection failed. Check the network settings.");
    } else if (status == WL_CONNECTION_LOST) {
        Serial.println("Wi-Fi: connection timed out.");
    } else if (previousStatus == WL_CONNECTED) {
        Serial.println("Wi-Fi: disconnected.");
    }
    previousStatus = status;
}
}

namespace networkClock {
void begin() {
    if (!wifiConfigured) {
        Serial.println("Wi-Fi: not configured.");
        return;
    }

    Serial.println("Wi-Fi: connecting on 2.4 GHz.");
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.setHostname("shoepod");
    WiFi.setAutoReconnect(true);
    lastConnectAttemptMs = millis();
    if (WiFi.begin(SHOEPOD_WIFI_SSID, SHOEPOD_WIFI_PASSWORD) == WL_CONNECT_FAILED) {
        updateConnection(WL_CONNECT_FAILED);
    }
}

void poll() {
    if (!wifiConfigured) {
        return;
    }

    const uint32_t now = millis();
    const wl_status_t status = WiFi.status();
    updateConnection(status);
    if (status == WL_CONNECTED) {
        lastConnectAttemptMs = now;
        if (!clockReported && validTime(time(nullptr))) {
            clockReported = true;
            Serial.println("SNTP: system time available.");
        }
        return;
    }

    if (now - lastConnectAttemptMs >= reconnectIntervalMs) {
        lastConnectAttemptMs = now;
        Serial.println("Wi-Fi: retrying connection.");
        WiFi.disconnect(false, false);
        if (WiFi.begin(SHOEPOD_WIFI_SSID, SHOEPOD_WIFI_PASSWORD) == WL_CONNECT_FAILED) {
            updateConnection(WL_CONNECT_FAILED);
        }
    }
}

uint32_t epoch() {
    const time_t now = time(nullptr);
    return validTime(now) ? static_cast<uint32_t>(now) : 0;
}

void format(char (&text)[6]) {
    const time_t now = time(nullptr);
    struct tm localTime{};
    if (!validTime(now) || !localtime_r(&now, &localTime) ||
        strftime(text, sizeof(text), "%H:%M", &localTime) == 0) {
        text[0] = '\0';
    }
}
}
