// =============================================================================
//  Serial console of the watch (USB, 115200 not needed: native USB).
//  Same idea as the helmet's serial commands: every piece of data and every action
//  of the watch can be read or triggered from a terminal or the dashboard's USB page.
//
//  Commands (one per line):
//    help | info | status (one-line JSON) | wifi | wifiscan | wifiset {"ssid":"..","pass":".."}
//    wififorget | sos | soscancel | ack <alarm code> | wake | reboot
// =============================================================================
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "cJSON.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ssh_service.hpp"

namespace ssh {
namespace {

constexpr const char *TAG = "SSH:console";
bool s_log_on = false;      // ESP-IDF log lines on the USB port: off by default

void out(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if (n > (int)sizeof(buf) - 1) {
        n = sizeof(buf) - 1;
    }
    usb_serial_jtag_write_bytes(buf, n, pdMS_TO_TICKS(100));
}

// ---- Pairing helpers: "AA:BB:CC:DD:EE:FF" and a 32-character hex key
bool parseMac(const char *s, uint8_t out[6])
{
    unsigned v[6];
    if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) {
        return false;
    }
    for (int i = 0; i < 6; i++) {
        if (v[i] > 255) {
            return false;
        }
        out[i] = (uint8_t)v[i];
    }
    return true;
}

bool parseKey(const char *s, uint8_t out[16])
{
    if (strlen(s) != 32) {
        return false;
    }
    for (int i = 0; i < 16; i++) {
        char b[3] = {s[2 * i], s[2 * i + 1], 0};
        char *end = nullptr;
        const long v = strtol(b, &end, 16);
        if (*end) {
            return false;
        }
        out[i] = (uint8_t)v;
    }
    return true;
}

// Long strings do not fit the 512-byte buffer of out(): write them in pieces
void outRaw(const char *text)
{
    const size_t len = strlen(text);
    for (size_t i = 0; i < len; i += 200) {
        usb_serial_jtag_write_bytes(text + i, (len - i) < 200 ? (len - i) : 200, pdMS_TO_TICKS(200));
    }
}

void wifiScan()
{
    turnRadioOn();
    vTaskDelay(pdMS_TO_TICKS(1500));
    wifi_scan_config_t scan = {};
    scan.show_hidden = false;
    esp_err_t r = esp_wifi_scan_start(&scan, true);        // blocks about 2-3 s
    if (r != ESP_OK) {
        out("[WIFI] scan failed: %s\r\n", esp_err_to_name(r));
        return;
    }
    uint16_t n = 20;
    static wifi_ap_record_t recs[20];
    esp_wifi_scan_get_ap_records(&n, recs);
    cJSON *root = cJSON_CreateObject();
    cJSON *list = cJSON_AddArrayToObject(root, "scan");
    for (int i = 0; i < n; i++) {
        if (!recs[i].ssid[0]) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ssid", (const char *)recs[i].ssid);
        cJSON_AddNumberToObject(o, "rssi", recs[i].rssi);
        cJSON_AddNumberToObject(o, "ch", recs[i].primary);
        cJSON_AddBoolToObject(o, "open", recs[i].authmode == WIFI_AUTH_OPEN);
        cJSON_AddItemToArray(list, o);
    }
    char *text = cJSON_PrintUnformatted(root);
    if (text) {
        outRaw(text);
        out("\r\n");
        cJSON_free(text);
    }
    cJSON_Delete(root);
}

void printStatusJson()
{
    Snapshot s;
    if (!snapshot(s)) {
        out("{\"error\":\"service not ready\"}\r\n");
        return;
    }
    out("{\"mac\":\"%02X:%02X:%02X:%02X:%02X:%02X\",\"paired\":%s,\"helmet_mac\":\"", s.watch_mac[0], s.watch_mac[1],
        s.watch_mac[2], s.watch_mac[3], s.watch_mac[4], s.watch_mac[5], s.paired ? "true" : "false");
    if (s.paired) {
        out("%02X:%02X:%02X:%02X:%02X:%02X", s.helmet_mac[0], s.helmet_mac[1], s.helmet_mac[2], s.helmet_mac[3],
            s.helmet_mac[4], s.helmet_mac[5]);
    }
    out("\",\"log\":%s,\"uptime_s\":%lld,\"battery\":%d,\"charging\":%s,\"wifi\":%s,\"ssid\":\"%s\",\"radio_on\":%s,"
        "\"espnow\":%s,\"helmet_link\":%s,\"channel\":%u,",
        s_log_on ? "true" : "false", (long long)(esp_timer_get_time() / 1000000), s.battery,
        s.charging ? "true" : "false",
        s.wifi_connected ? "true" : "false", s.wifi_ssid, s.radio_on ? "true" : "false",
        s.espnow_ready ? "true" : "false", s.link ? "true" : "false", (unsigned)s.channel);
    out("\"max30102\":%s,\"imu\":%s,\"contact\":%s,\"still\":%s,\"vitals_valid\":%s,\"bpm\":%u,\"spo2\":%u,",
        s.vitals.sensor_ok ? "true" : "false", s.vitals.imu_ok ? "true" : "false",
        s.vitals.contact ? "true" : "false", s.vitals.still ? "true" : "false", s.vitals.valid ? "true" : "false",
        (unsigned)s.vitals.bpm, (unsigned)s.vitals.spo2);
    if (s.have_status) {
        out("\"helmet\":{\"temp_c\":%.1f,\"humidity\":%u,\"gas_level\":%u,\"gps_fix\":%u,\"sats\":%u,"
            "\"battery\":%u,\"active_alarms\":%u},",
            s.status.temp_x10 / 10.0, (unsigned)s.status.hum, (unsigned)s.status.gas_level,
            (unsigned)s.status.gps_fix, (unsigned)s.status.sats, (unsigned)s.status.bat_helmet,
            (unsigned)s.status.active_alarms);
    }
    out("\"sos\":\"%s\",\"alarms\":[", s.sos == SosState::Idle ? "idle" : (s.sos == SosState::Sending ? "sending" : "sent"));
    bool first = true;
    for (int c = 1; c < ALARM_COUNT; c++) {
        if (s.alarm_state[c] != ALARM_STATE_CLEARED) {
            out("%s%d", first ? "" : ",", c);
            first = false;
        }
    }
    out("]}\r\n");
}

void printInfo()
{
    Snapshot s;
    if (!snapshot(s)) {
        out("service not ready\r\n");
        return;
    }
    out("------------------------------------------------\r\n");
    out("Watch MAC %02X:%02X:%02X:%02X:%02X:%02X  uptime %lld s\r\n", s.watch_mac[0], s.watch_mac[1], s.watch_mac[2],
        s.watch_mac[3], s.watch_mac[4], s.watch_mac[5], (long long)(esp_timer_get_time() / 1000000));
    if (s.paired) {
        out("Paired helmet %02X:%02X:%02X:%02X:%02X:%02X\r\n", s.helmet_mac[0], s.helmet_mac[1], s.helmet_mac[2],
            s.helmet_mac[3], s.helmet_mac[4], s.helmet_mac[5]);
    } else {
        out("Not paired with a helmet (use: pair <helmet MAC> <key>)\r\n");
    }
    out("Battery %d %%%s\r\n", s.battery, s.charging ? " (charging)" : "");
    out("Wi-Fi %s \"%s\"  radio %s  ESP-NOW %s  helmet link %s  channel %u\r\n",
        s.wifi_connected ? "connected" : "not connected", s.wifi_ssid, s.radio_on ? "on" : "off",
        s.espnow_ready ? "ready" : "off", s.link ? "OK" : "--", (unsigned)s.channel);
    out("MAX30102 %s  IMU %s  contact %s  still %s  valid %s  BPM %u  SpO2 %u\r\n",
        s.vitals.sensor_ok ? "OK" : "--", s.vitals.imu_ok ? "OK" : "--", s.vitals.contact ? "yes" : "no",
        s.vitals.still ? "yes" : "no", s.vitals.valid ? "yes" : "no", (unsigned)s.vitals.bpm, (unsigned)s.vitals.spo2);
    if (s.have_status) {
        out("Helmet: %.1f C  %u %%  gas level %u  GPS fix %u (%u sat)  battery %u %%  active alarms %u\r\n",
            s.status.temp_x10 / 10.0, (unsigned)s.status.hum, (unsigned)s.status.gas_level,
            (unsigned)s.status.gps_fix, (unsigned)s.status.sats, (unsigned)s.status.bat_helmet,
            (unsigned)s.status.active_alarms);
    } else {
        out("Helmet: no status received yet\r\n");
    }
    out("------------------------------------------------\r\n");
}

void showWifi()
{
    Snapshot s;
    wifi_config_t cfg = {};
    const bool have = snapshot(s);
    const esp_err_t r = esp_wifi_get_config(WIFI_IF_STA, &cfg);
    out("Wi-Fi %s \"%s\"  saved \"%s\"%s\r\n", (have && s.wifi_connected) ? "connected" : "not connected",
        have ? s.wifi_ssid : "", r == ESP_OK ? (const char *)cfg.sta.ssid : "?",
        (have && s.radio_on) ? "" : "  (radio off)");
}

void wifiSet(const char *json)
{
    cJSON *root = cJSON_Parse(json);
    const cJSON *ssid = root ? cJSON_GetObjectItemCaseSensitive(root, "ssid") : nullptr;
    const cJSON *pass = root ? cJSON_GetObjectItemCaseSensitive(root, "pass") : nullptr;
    if (!cJSON_IsString(ssid) || !ssid->valuestring[0] || strlen(ssid->valuestring) > 32 ||
            (cJSON_IsString(pass) && strlen(pass->valuestring) > 63)) {
        out("[WIFI] wifiset failed: need JSON with ssid (max 32) and pass (max 63)\r\n");
        cJSON_Delete(root);
        return;
    }
    turnRadioOn();                                       // Wi-Fi must be on (Settings state)
    vTaskDelay(pdMS_TO_TICKS(1500));
    wifi_config_t cfg = {};
    strncpy((char *)cfg.sta.ssid, ssid->valuestring, sizeof(cfg.sta.ssid) - 1);
    if (cJSON_IsString(pass)) {
        strncpy((char *)cfg.sta.password, pass->valuestring, sizeof(cfg.sta.password) - 1);
    }
    cfg.sta.threshold.authmode = cfg.sta.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    cfg.sta.pmf_cfg.capable = true;
    esp_wifi_disconnect();
    esp_err_t r = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (r == ESP_OK) {
        r = esp_wifi_connect();
    }
    out("[WIFI] Watch Wi-Fi set to \"%s\": %s\r\n", ssid->valuestring, r == ESP_OK ? "connecting" : esp_err_to_name(r));
    cJSON_Delete(root);
}

void wifiForget()
{
    wifi_config_t cfg = {};
    esp_wifi_disconnect();
    const esp_err_t r = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    out("[WIFI] Saved watch Wi-Fi erased: %s\r\n", r == ESP_OK ? "ok" : esp_err_to_name(r));
}

void handleLine(char *line)
{
    while (*line == ' ') {
        line++;
    }
    if (!*line) {
        return;
    }
    if (strcmp(line, "help") == 0) {
        out("Commands: help | info | status | log [on|off] | pair <helmet MAC> <key> | unpair | wifi | wifiscan | wifiset {json} | wififorget | sos | soscancel | ack <code> | wake | reboot\r\n");
    } else if (strcmp(line, "log on") == 0 || strcmp(line, "log off") == 0 || strcmp(line, "log") == 0) {
        if (strcmp(line, "log on") == 0) {
            s_log_on = true;
            esp_log_level_set("*", ESP_LOG_INFO);
        } else if (strcmp(line, "log off") == 0) {
            s_log_on = false;
            esp_log_level_set("*", ESP_LOG_NONE);
        }
        out("[LOG] ESP-IDF log lines %s\r\n", s_log_on ? "ON (log off to stop)" : "OFF (log on to see events)");
    } else if (strncmp(line, "pair ", 5) == 0) {       // pair <helmet MAC> <32 hex key>
        char macText[32] = {};
        char keyText[48] = {};
        uint8_t mac[6], key[16];
        if (sscanf(line + 5, "%31s %47s", macText, keyText) == 2 && parseMac(macText, mac) && parseKey(keyText, key) &&
                pairWith(mac, key)) {
            out("[PAIR] paired with helmet %s\r\n", macText);
        } else {
            out("[PAIR] failed. Usage: pair AA:BB:CC:DD:EE:FF <32 hex characters>\r\n");
        }
    } else if (strcmp(line, "unpair") == 0) {
        unpair();
        out("[PAIR] unpaired: the watch no longer talks to any helmet\r\n");
    } else if (strcmp(line, "info") == 0) {
        printInfo();
    } else if (strcmp(line, "status") == 0) {
        printStatusJson();
    } else if (strcmp(line, "wifi") == 0) {
        showWifi();
    } else if (strcmp(line, "wifiscan") == 0) {
        wifiScan();
    } else if (strncmp(line, "wifiset ", 8) == 0) {
        wifiSet(line + 8);
    } else if (strcmp(line, "wififorget") == 0) {
        wifiForget();
    } else if (strcmp(line, "sos") == 0) {
        requestSos();
        out("[SOS] requested\r\n");
    } else if (strcmp(line, "soscancel") == 0) {
        requestSosCancel();
        out("[SOS] cancel requested\r\n");
    } else if (strncmp(line, "ack ", 4) == 0) {
        const int code = atoi(line + 4);
        if (code > 0 && code < ALARM_COUNT) {
            requestAlarmAck((uint8_t)code);
            out("[ALARM] acknowledge %d requested\r\n", code);
        } else {
            out("Usage: ack <alarm code 1..%d>\r\n", ALARM_COUNT - 1);
        }
    } else if (strcmp(line, "wake") == 0) {
        requestWake();
        out("[SCREEN] wake requested\r\n");
    } else if (strcmp(line, "reboot") == 0) {
        out("[SYSTEM] rebooting\r\n");
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
    } else {
        out("Unknown command. Type help\r\n");
    }
}

void consoleTask(void *)
{
    char line[320];
    size_t n = 0;
    for (;;) {
        uint8_t c;
        if (usb_serial_jtag_read_bytes(&c, 1, pdMS_TO_TICKS(100)) != 1) {
            continue;
        }
        if (c == '\n' || c == '\r') {
            line[n] = 0;
            if (n) {
                handleLine(line);
            }
            n = 0;
        } else if (n < sizeof(line) - 1) {
            line[n++] = (char)c;
        }
    }
}

} // namespace

void consoleStart()
{
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.rx_buffer_size = 512;
    cfg.tx_buffer_size = 1024;
    const esp_err_t r = usb_serial_jtag_driver_install(&cfg);
    if (r != ESP_OK && r != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "USB serial driver failed: %s", esp_err_to_name(r));
        return;
    }
    if (xTaskCreate(consoleTask, "ssh_console", 6144, nullptr, 3, nullptr) != pdPASS) {
        ESP_LOGW(TAG, "Console task failed to start");
        return;
    }
    ESP_LOGI(TAG, "Serial console ready (type help; log on shows the log lines again)");
    esp_log_level_set("*", ESP_LOG_NONE);        // quiet by default: no continuous log on the USB port
}

} // namespace ssh
