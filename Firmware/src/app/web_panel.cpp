#include "app/web_panel.h"
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <StreamString.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_partition.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <stdlib.h>
#include "app/network_clock.h"
#include "app/ota.h"
#include "app/web_history.h"
#include "devices/ags10.h"

namespace {
using namespace webPanel;
using actuators::Channel;
using actuators::FanLevel;

extern const char indexStart[] asm("_binary_data_index_html_start");
extern const char indexEnd[] asm("_binary_data_index_html_end");
extern const char cssStart[] asm("_binary_data_app_css_start");
extern const char cssEnd[] asm("_binary_data_app_css_end");
extern const char scriptStart[] asm("_binary_data_app_js_start");
extern const char scriptEnd[] asm("_binary_data_app_js_end");

constexpr char jsonType[] = "application/json; charset=utf-8";
constexpr char writeHeader[] = "X-ShoePod-Request";
constexpr char mdnsName[] = "shoepod";
constexpr const char* channelKeys[] = {"fan", "heater", "uv", "ionizer"};
constexpr const char* levelKeys[] = {"off", "low", "medium", "high"};

struct SharedState {
    Status status;
    webRules::Rules rules;
};

struct Reply {
    uint32_t id;
    Result result;
};

WebServer server(80);
SharedState state{};
portMUX_TYPE stateLock = portMUX_INITIALIZER_UNLOCKED;
StaticQueue_t requestQueueStorage;
StaticQueue_t replyQueueStorage;
uint8_t requestStorage[sizeof(Request)];
uint8_t replyStorage[sizeof(Reply)];
QueueHandle_t requestQueue = nullptr;
QueueHandle_t replyQueue = nullptr;
uint32_t lastRequestId = 0;

// Arduino WebServer handles one request at a time. Buffer history into chunks
// instead of issuing a TCP write for each JSON field.
class HistoryResponse : public Print {
public:
    size_t write(uint8_t value) override {
        buffer[length++] = static_cast<char>(value);
        if (length == sizeof(buffer)) {
            flushChunk();
        }
        return 1;
    }

    void flushChunk() {
        if (length) {
            if (server.client().connected()) {
                server.sendContent(buffer, length);
            }
            length = 0;
        }
    }

private:
    char buffer[1024];
    size_t length = 0;
};

SharedState snapshot() {
    portENTER_CRITICAL(&stateLock);
    const SharedState copy = state;
    portEXIT_CRITICAL(&stateLock);
    return copy;
}

void noCache() {
    server.sendHeader("Cache-Control", "no-store");
    server.sendHeader("X-Content-Type-Options", "nosniff");
}

void sendJson(int code, const String& body) {
    noCache();
    server.send(code, jsonType, body);
}

void sendError(int status, const char* message) {
    StreamString body;
    body.printf("{\"error\":\"%s\"}", message);
    sendJson(status, body);
}

const char* boolean(bool value) {
    return value ? "true" : "false";
}

void writeTimers(Print& out, const uint32_t (&values)[actuators::COUNT]) {
    out.print('{');
    for (uint8_t i = 0; i < actuators::COUNT; ++i) {
        out.printf("%s\"%s\":%lu", i ? "," : "", channelKeys[i], static_cast<unsigned long>(values[i]));
    }
    out.print('}');
}

void sendStatus() {
    const Status current = snapshot().status;
    const auto& reading = current.reading;
    StreamString body;
    body.reserve(640);
    body.printf("{\"online\":true,\"time\":%lu,\"tempC\":", static_cast<unsigned long>(current.time));
    if (reading.ahtValid) {
        body.printf("%.1f,\"humidity\":%.1f", reading.temperatureC, reading.humidity);
    } else {
        body.print("null,\"humidity\":null");
    }
    body.print(",\"tvoc\":");
    if (reading.agsValid) {
        body.print(reading.tvocPpb);
    } else {
        body.print("null");
    }
    body.printf(
        ",\"agsWarming\":%s,\"agsDebug\":\"%s\",\"doorClosed\":%s,\"mode\":\"%s\",\"dryPhase\":\"%s\",",
        boolean(reading.agsWarming), ags10::debugText(), boolean(current.doorClosed),
        current.automatic ? "auto" : "manual", current.dryPhase);
    body.printf(
        "\"cooling\":%s,\"venting\":%s,\"alarms\":{\"overTemp\":%s,\"highTvoc\":%s,\"highHumidity\":%s},"
        "\"outputs\":{\"fan\":\"%s\",\"heater\":%s,\"uv\":%s,\"ionizer\":%s},\"timers\":",
        boolean(current.cooling), boolean(current.venting),
        boolean(current.overTempAlarm), boolean(current.highTvocAlarm),
        boolean(current.highHumidityAlarm), levelKeys[static_cast<uint8_t>(current.fan)],
        boolean(current.outputs[actuators::HEATER]), boolean(current.outputs[actuators::UV]),
        boolean(current.outputs[actuators::IONIZER]));
    writeTimers(body, current.timers);
    body.print(",\"limits\":");
    writeTimers(body, current.limits);
    body.print(",\"adjustLimits\":");
    writeTimers(body, current.adjustLimits);
    body.print(",\"notices\":{");
    for (uint8_t i = 0; i < actuators::COUNT; ++i) {
        body.printf("%s\"%s\":", i ? "," : "", channelKeys[i]);
        if (current.notices[i]) {
            body.printf("\"%s\"", current.notices[i]);
        } else {
            body.print("null");
        }
    }
    body.print("}}");
    sendJson(200, body);
}

void sendRules() {
    const webRules::Rules rules = snapshot().rules;
    StreamString body;
    body.printf("{\"humidityOn\":%g,\"humidityOff\":%g,\"tvocOn\":%lu,\"tvocOff\":%lu}",
        rules.humidityOn, rules.humidityOff, static_cast<unsigned long>(rules.tvocOn),
        static_cast<unsigned long>(rules.tvocOff));
    sendJson(200, body);
}

void sendHistory() {
    noCache();
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, jsonType, "");
    HistoryResponse output;
    webHistory::writeJson(output, networkClock::epoch());
    output.flushChunk();
    server.sendContent("", 0);
}

String dashboardHost() {
    return String(mdnsName) + ".local";
}

bool isAllowedWrite() {
    const String ip = WiFi.localIP().toString();
    const String name = dashboardHost();
    String host = server.hostHeader();
    if (host.endsWith(":80")) {
        host.remove(host.length() - 3);
    }
    return server.header(writeHeader) == "1" &&
        (host == ip || host.equalsIgnoreCase(name) || host.equalsIgnoreCase(mdnsName));
}

bool allowWrite() {
    if (isAllowedWrite()) {
        return true;
    }
    sendError(403, "请从鞋柜的局域网地址打开控制页面");
    return false;
}

bool decimal(const String& text, uint32_t limit, uint32_t& result) {
    if (!text.length() || text.length() > 9) {
        return false;
    }
    uint32_t value = 0;
    for (size_t i = 0; i < text.length(); ++i) {
        const char ch = text[i];
        if (ch < '0' || ch > '9') {
            return false;
        }
        value = value * 10 + static_cast<uint32_t>(ch - '0');
        if (value > limit) {
            return false;
        }
    }
    result = value;
    return true;
}

bool number(const String& text, float& result) {
    if (!text.length() || text.length() > 24) {
        return false;
    }
    char* end = nullptr;
    result = strtof(text.c_str(), &end);
    return end == text.c_str() + text.length();
}

void submit(Request request) {
    request.id = ++lastRequestId;
    request.queuedAt = millis();
    if (xQueueSend(requestQueue, &request, 0) != pdTRUE) {
        sendError(503, "鞋柜正在处理另一项操作，请稍后重试");
        return;
    }
    Reply response{};
    // A late result can be left by a previous timed-out request.
    while (response.id != request.id && millis() - request.queuedAt < 1800) {
        xQueueReceive(replyQueue, &response, pdMS_TO_TICKS(50));
    }
    if (response.id != request.id) {
        sendError(503, "设备响应超时，请刷新状态后再操作");
    } else if (response.result.error) {
        sendError(response.result.status, response.result.error);
    } else if (request.action == Action::SaveRules || request.action == Action::ResetRules) {
        sendRules();
    } else {
        sendStatus();
    }
}

void updateMode() {
    if (!allowWrite()) {
        return;
    }
    const String mode = server.arg("mode");
    if (mode != "auto" && mode != "manual") {
        sendError(400, "请选择自动或手动模式");
        return;
    }
    Request request{};
    request.action = mode == "auto" ? Action::Auto : Action::Manual;
    submit(request);
}

void updateRules() {
    if (!allowWrite()) {
        return;
    }
    Request request{};
    if (server.arg("reset") == "1") {
        request.action = Action::ResetRules;
    } else {
        request.action = Action::SaveRules;
        auto& rules = request.rules;
        if (!number(server.arg("humidityOn"), rules.humidityOn) ||
            !number(server.arg("humidityOff"), rules.humidityOff) ||
            !decimal(server.arg("tvocOn"), webRules::MaxTvocPpb, rules.tvocOn) ||
            !decimal(server.arg("tvocOff"), webRules::MaxTvocPpb, rules.tvocOff) ||
            !webRules::valid(rules)) {
            sendError(400, "湿度须在 0–100%，TVOC 须在 0–99999 ppb，且启动值须大于停止值");
            return;
        }
    }
    submit(request);
}

void updateManual() {
    if (!allowWrite()) {
        return;
    }
    Request request{};
    const String device = server.arg("device");
    const String action = server.arg("action");
    uint8_t i = 0;
    while (i < actuators::COUNT && device != channelKeys[i]) {
        ++i;
    }
    if (i == actuators::COUNT) {
        sendError(400, "未知设备");
        return;
    }
    request.channel = static_cast<Channel>(i);
    if (action == "stop") {
        request.action = Action::Stop;
        submit(request);
        return;
    }
    if ((action != "start" && action != "adjust") ||
        !decimal(server.arg("seconds"), UINT32_MAX / 1000, request.seconds) || request.seconds == 0) {
        sendError(400, "请提交有效的操作和正整数秒数");
        return;
    }
    request.action = action == "start" ? Action::Start : Action::Adjust;
    if (request.action == Action::Start && request.channel == actuators::FAN) {
        const String level = server.arg("level");
        uint8_t index = 1;
        while (index < sizeof(levelKeys) / sizeof(levelKeys[0]) && level != levelKeys[index]) {
            ++index;
        }
        if (index == sizeof(levelKeys) / sizeof(levelKeys[0])) {
            sendError(400, "请选择风扇的低挡、中挡或高挡");
            return;
        }
        request.level = static_cast<FanLevel>(index);
    }
    submit(request);
}

constexpr char otaPageHtml[] PROGMEM = R"HTML(<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ShoePod 无线升级 (OTA)</title>
<style>
body{font-family:system-ui,-apple-system,sans-serif;background:#f4f5f7;color:#1f2937;margin:0;padding:24px}
.card{max-width:460px;margin:0 auto;background:#fff;border-radius:12px;padding:20px;box-shadow:0 2px 10px rgba(0,0,0,.06)}
h1{font-size:18px;margin:0 0 8px}p{font-size:13px;color:#4b5563;line-height:1.5}
input[type=file]{width:100%;margin:12px 0;padding:10px;border:1px dashed #cbd5e1;border-radius:8px;box-sizing:border-box}
button{width:100%;padding:10px;border:0;border-radius:8px;background:#2563eb;color:#fff;font-size:15px;cursor:pointer}
button:disabled{opacity:.5;cursor:not-allowed}
progress{width:100%;height:14px;margin-top:12px;display:none}
#msg{margin-top:12px;font-size:13px;word-break:break-all}
a{color:#2563eb;text-decoration:none;font-size:13px}
</style></head><body><div class="card">
<h1>ShoePod 固件无线升级</h1>
<p>请选择编译生成的 <code>firmware.bin</code>（位于 <code>.pio/build/onehorse32dev/firmware.bin</code>）。升级期间所有负载会自动关闭，完成后设备自动重启。</p>
<input id="f" type="file" accept=".bin,application/octet-stream">
<button id="b">上传并升级</button>
<progress id="p" max="100" value="0"></progress>
<div id="msg"></div>
<p style="margin-top:16px"><a href="/">← 返回控制面板</a></p>
</div><script>
const f=document.getElementById('f'),b=document.getElementById('b'),p=document.getElementById('p'),m=document.getElementById('msg');
b.onclick=()=>{
  if(!f.files.length){m.textContent='请先选择 .bin 固件文件';return;}
  const fd=new FormData();fd.append('firmware',f.files[0]);
  const x=new XMLHttpRequest();x.open('POST','/api/ota');
  x.setRequestHeader('X-ShoePod-Request','1');
  b.disabled=true;p.style.display='block';p.value=0;m.textContent='正在上传固件...';
  x.upload.onprogress=e=>{if(e.lengthComputable){const v=Math.round(e.loaded*100/e.total);p.value=v;m.textContent='上传进度：'+v+'%';}};
  x.onload=()=>{
    if(x.status===200){p.value=100;m.textContent='升级成功！设备正在重启，请约 5 秒后刷新页面。';}
    else{b.disabled=false;try{m.textContent='升级失败：'+(JSON.parse(x.responseText).error||x.status);}catch{m.textContent='升级失败：HTTP '+x.status;}}
  };
  x.onerror=()=>{b.disabled=false;m.textContent='网络中断，请检查连接后重试';};
  x.send(fd);
};
</script></body></html>)HTML";

struct WebOtaState {
    bool allowed = false;
    bool started = false;
    bool succeeded = false;
    int statusCode = 400;
    String error;
};

WebOtaState webOta{};

void handleOtaUpload() {
    HTTPUpload& upload = server.upload();
    if (upload.status == UPLOAD_FILE_START) {
        webOta = {};
        if (!isAllowedWrite()) {
            webOta.statusCode = 403;
            webOta.error = "请从鞋柜的局域网地址打开升级页面";
            return;
        }
        webOta.allowed = true;
        ota::beginExternalUpdate();
        // Give the main control loop a moment to turn off all actuators before writing flash.
        vTaskDelay(pdMS_TO_TICKS(30));
        Serial.printf("WebOTA: start (%s)\n", upload.filename.c_str());
        if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
            webOta.statusCode = 500;
            webOta.error = Update.errorString();
            Serial.printf("WebOTA: begin failed (%s)\n", webOta.error.c_str());
            ota::endExternalUpdate();
            return;
        }
        webOta.started = true;
    } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (!webOta.started || webOta.error.length()) {
            return;
        }
        if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
            webOta.statusCode = 500;
            webOta.error = Update.errorString();
            Serial.printf("WebOTA: write failed (%s)\n", webOta.error.c_str());
        }
    } else if (upload.status == UPLOAD_FILE_END) {
        if (!webOta.started) {
            return;
        }
        if (webOta.error.length()) {
            Update.abort();
            ota::endExternalUpdate();
            return;
        }
        if (upload.totalSize == 0) {
            Update.abort();
            webOta.statusCode = 400;
            webOta.error = "固件文件为空";
            ota::endExternalUpdate();
            return;
        }
        if (Update.end(true)) {
            webOta.succeeded = true;
            Serial.printf("WebOTA: complete (%u bytes), rebooting.\n",
                static_cast<unsigned>(upload.totalSize));
        } else {
            webOta.statusCode = 500;
            webOta.error = Update.errorString();
            Serial.printf("WebOTA: end failed (%s)\n", webOta.error.c_str());
            ota::endExternalUpdate();
        }
    } else if (upload.status == UPLOAD_FILE_ABORTED) {
        if (webOta.started) {
            Update.abort();
            ota::endExternalUpdate();
        }
        webOta.statusCode = 400;
        webOta.error = "上传已中断";
        Serial.println("WebOTA: aborted.");
    }
}

void handleOtaComplete() {
    if (!webOta.allowed) {
        sendError(webOta.statusCode, webOta.error.length() ? webOta.error.c_str() : "拒绝访问");
        return;
    }
    if (!webOta.succeeded) {
        if (webOta.started) {
            ota::endExternalUpdate();
        }
        sendError(webOta.statusCode, webOta.error.length() ? webOta.error.c_str() : "未收到有效固件");
        return;
    }
    sendJson(200, "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(350));
    ESP.restart();
}

void sendAsset(const char* type, const char* begin, const char* end) {
    noCache();
    server.sendHeader("X-Frame-Options", "DENY");
    const size_t length = reinterpret_cast<uintptr_t>(end) - reinterpret_cast<uintptr_t>(begin);
    server.send_P(200, type, begin, length);
}

void webTask(void*) {
    const char* headers[] = {writeHeader};
    server.collectHeaders(headers, 1);
    server.on("/", HTTP_GET, [] { sendAsset("text/html; charset=utf-8", indexStart, indexEnd); });
    server.on("/index.html", HTTP_GET, [] { sendAsset("text/html; charset=utf-8", indexStart, indexEnd); });
    server.on("/app.css", HTTP_GET, [] { sendAsset("text/css; charset=utf-8", cssStart, cssEnd); });
    server.on("/app.js", HTTP_GET, [] { sendAsset("text/javascript; charset=utf-8", scriptStart, scriptEnd); });
    server.on("/api/status", HTTP_GET, sendStatus);
    server.on("/api/history", HTTP_GET, sendHistory);
    server.on("/api/rules", HTTP_GET, sendRules);
    server.on("/api/rules", HTTP_POST, updateRules);
    server.on("/api/mode", HTTP_POST, updateMode);
    server.on("/api/manual", HTTP_POST, updateManual);
    server.on("/ota", HTTP_GET, [] {
        noCache();
        server.sendHeader("X-Frame-Options", "DENY");
        server.send_P(200, "text/html; charset=utf-8", otaPageHtml);
    });
    server.on("/api/ota", HTTP_POST, handleOtaComplete, handleOtaUpload);
    server.onNotFound([] { sendError(404, "地址不存在"); });
    IPAddress listeningIp;
    bool mdnsActive = false;
    uint32_t lastMdnsAttempt = 0;
    for (;;) {
        const IPAddress ip = WiFi.status() == WL_CONNECTED ? WiFi.localIP() : IPAddress();
        if (ip != listeningIp) {
            if (mdnsActive) {
                MDNS.end();
                mdnsActive = false;
            }
            if (listeningIp != IPAddress()) {
                server.stop();
            }
            if (ip != IPAddress()) {
                server.begin();
                lastMdnsAttempt = millis();
                mdnsActive = MDNS.begin(mdnsName);
                if (mdnsActive) {
                    MDNS.addService("http", "tcp", 80);
                    MDNS.addService("arduino", "tcp", 3232);
                    Serial.printf("ShoePod dashboard: http://%s/\n", dashboardHost().c_str());
                } else {
                    MDNS.end();
                    Serial.println("ShoePod dashboard: mDNS unavailable.");
                }
                Serial.printf("ShoePod dashboard IP: http://%s/\n", ip.toString().c_str());
            }
            listeningIp = ip;
        }
        if (listeningIp != IPAddress()) {
            if (!mdnsActive && millis() - lastMdnsAttempt >= 5000) {
                lastMdnsAttempt = millis();
                mdnsActive = MDNS.begin(mdnsName);
                if (mdnsActive) {
                    MDNS.addService("http", "tcp", 80);
                    MDNS.addService("arduino", "tcp", 3232);
                    Serial.printf("ShoePod dashboard: http://%s/\n", dashboardHost().c_str());
                } else {
                    MDNS.end();
                }
            }
            server.handleClient();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

bool historyPartitionIsBlank() {
    const esp_partition_t* partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "spiffs");
    if (!partition) {
        return false;
    }
    uint8_t bytes[512];
    for (size_t offset = 0; offset < partition->size; offset += sizeof(bytes)) {
        const size_t remaining = partition->size - offset;
        const size_t length = remaining < sizeof(bytes) ? remaining : sizeof(bytes);
        if (esp_partition_read(partition, offset, bytes, length) != ESP_OK) {
            return false;
        }
        for (size_t i = 0; i < length; ++i) {
            if (bytes[i] != 0xff) {
                return false;
            }
        }
    }
    return true;
}
}

namespace webPanel {
void begin() {
    const bool mounted = LittleFS.begin() || (historyPartitionIsBlank() && LittleFS.begin(true));
    webHistory::begin(mounted);
    if (!mounted) {
        Serial.println("History: LittleFS unavailable; existing partition was not erased.");
    }
    requestQueue = xQueueCreateStatic(1, sizeof(Request), requestStorage, &requestQueueStorage);
    replyQueue = xQueueCreateStatic(1, sizeof(Reply), replyStorage, &replyQueueStorage);
    if (xTaskCreate(webTask, "shoepod-http", 8192, nullptr, 1, nullptr) != pdPASS) {
        Serial.println("Dashboard: could not start HTTP task.");
    }
}

void publish(const Status& status, const webRules::Rules& rules) {
    portENTER_CRITICAL(&stateLock);
    state.status = status;
    state.rules = rules;
    portEXIT_CRITICAL(&stateLock);
}

bool receive(Request& request) {
    return requestQueue && xQueueReceive(requestQueue, &request, 0) == pdTRUE;
}

void reply(uint32_t id, Result result) {
    const Reply response{id, result};
    xQueueOverwrite(replyQueue, &response);
}
}
