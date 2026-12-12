#include "app/ota.h"
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <WiFi.h>
#include <atomic>
#include "devices/actuators.h"
#include "devices/buzzer.h"

namespace {
constexpr char otaHostname[] = "shoepod";
constexpr uint16_t otaPort = 3232;

std::atomic<bool> updating{false};
IPAddress listeningIp;
uint8_t lastPercent = 255;
}

namespace ota {
void begin() {
    ArduinoOTA.setHostname(otaHostname);
    ArduinoOTA.setPort(otaPort);
    ArduinoOTA.setTimeout(10000);
    // mDNS is managed centrally by webPanel so HTTP and OTA share one MDNS instance.
    ArduinoOTA.setMdnsEnabled(false);
    ArduinoOTA.setRebootOnSuccess(true);

    ArduinoOTA.onStart([] {
        updating.store(true);
        lastPercent = 255;
        actuators::allOff();
        buzzer::off();
        const char* target = ArduinoOTA.getCommand() == U_FLASH ? "firmware" : "filesystem";
        Serial.printf("OTA: updating %s...\n", target);
    });

    ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
        if (!total) {
            return;
        }
        const uint8_t percent = static_cast<uint8_t>((progress * 100u) / total);
        if (lastPercent == 255 || percent >= lastPercent + 10 || percent == 100) {
            lastPercent = percent;
            Serial.printf("OTA: %u%%\n", static_cast<unsigned>(percent));
        }
    });

    ArduinoOTA.onEnd([] {
        actuators::allOff();
        Serial.println("OTA: complete, rebooting.");
    });

    ArduinoOTA.onError([](ota_error_t error) {
        actuators::allOff();
        updating.store(false);
        const char* reason = "unknown";
        switch (error) {
        case OTA_AUTH_ERROR: reason = "auth failed"; break;
        case OTA_BEGIN_ERROR: reason = "begin failed"; break;
        case OTA_CONNECT_ERROR: reason = "connect failed"; break;
        case OTA_RECEIVE_ERROR: reason = "receive failed"; break;
        case OTA_END_ERROR: reason = "end failed"; break;
        }
        Serial.printf("OTA: error (%s)\n", reason);
    });
}

void poll() {
    const IPAddress ip = WiFi.status() == WL_CONNECTED ? WiFi.localIP() : IPAddress();
    if (ip != listeningIp) {
        if (listeningIp != IPAddress()) {
            ArduinoOTA.end();
        }
        if (ip != IPAddress()) {
            ArduinoOTA.begin();
            Serial.printf("OTA: ready at %s:%u (%s.local)\n",
                ip.toString().c_str(), static_cast<unsigned>(otaPort), otaHostname);
        }
        listeningIp = ip;
    }
    if (listeningIp != IPAddress()) {
        ArduinoOTA.handle();
    }
}

bool active() {
    return updating.load();
}

void beginExternalUpdate() {
    updating.store(true);
}

void endExternalUpdate() {
    updating.store(false);
}
}
