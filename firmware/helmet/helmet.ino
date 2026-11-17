// =============================================================================
//  Smart Safety Helmet — helmet firmware
//  Board : Waveshare ESP32-C5-WIFI6-KIT-N16R8 (Arduino core esp32 >= 3.3)
//  Role  : reads the helmet sensors, receives vitals/SOS from the wrist (ESP-NOW),
//          evaluates alarms, and sends everything to the local server (MQTT).
//
//  Task layout (ESP32-C5 is single core, FreeRTOS schedules by priority):
//    sensorTask (priority 3, 100 Hz): MPU6050 + fall detection, MQ-2, DHT11, GPS,
//                                     battery, alarm engine, buzzer
//    loop()     (priority 1)        : ESP-NOW, Wi-Fi/MQTT, status LED, serial commands
//  So fall detection and the buzzer keep running even when MQTT is stuck.
// =============================================================================
#include <Arduino.h>
#include <time.h>
#include "config.h"
#include "app_state.h"
#include "sensors.h"
#include "alarms.h"
#include "espnow_link.h"
#include "mqtt_link.h"
#include "wifi_manager.h"
#include "serial_log.h"
#include <ArduinoJson.h>
#include <WiFi.h>

volatile bool     g_serialLog = false;   // background log lines: off by default (serial command `log on`)
HelmetState       g_state;
SemaphoreHandle_t g_stateMutex = nullptr;
QueueHandle_t     g_alarmQueue = nullptr;

uint32_t currentEpoch() {
  time_t t = time(nullptr);
  return t > 1700000000 ? (uint32_t)t : 0;   // before NTP sync, time() is small
}

// ------------------------------------------------------------ Sensor task --
static void sensorTask(void *) {
  TickType_t lastWake = xTaskGetTickCount();
  uint32_t nextAlarmEval = 0;
  for (;;) {
    uint32_t now = millis();
    FallEvent evt = sensorsUpdate(now);
    if (evt.type != FALL_EVT_NONE) alarmsHandleFallEvent(evt, now);
    if (now >= nextAlarmEval) {
      nextAlarmEval = now + 100;
      alarmsUpdate(now);
    }
    buzzerUpdate(now);
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(10));
  }
}

// --------------------------------------------------------------- Status LED --
//  blinking red = alarm / suspected fall, yellow = gas sensor warming up,
//  blinking blue = not connected to Wi-Fi/MQTT, slow purple = Wi-Fi setup mode,
//  green = normal
static void ledUpdate(uint32_t now) {
  HelmetState s;
  { StateLock lock; s = g_state; }
  bool blink = (now / 250) % 2;
  const uint8_t B = 24;   // low brightness to save power
  if (s.activeAlarms > 0 || s.fallPending) rgbLedWrite(PIN_RGB_LED, blink ? B : 0, 0, 0);
  else if (wifiManagerInSetup())           rgbLedWrite(PIN_RGB_LED, (now / 1000) % 2 ? B : 0, 0, (now / 1000) % 2 ? B : 0);
  else if (!s.mqttConnected)               rgbLedWrite(PIN_RGB_LED, 0, 0, blink ? B : 0);
  else if (s.gasLevel == GAS_WARMUP)       rgbLedWrite(PIN_RGB_LED, B, B / 2, 0);
  else                                     rgbLedWrite(PIN_RGB_LED, 0, B, 0);
}

// -------------------------------------------------------- Serial commands -
//  info | cal (gas calibration) | ack | sos (test SOS) | buzz | buzzstop | status (JSON) | log on/off (background log lines, default off) | hold/release (GPIO10 HIGH for measuring) | diag | mpu (30 s |a| monitor)
//  wifi (show Wi-Fi settings) | server <ip>[:port] (set the Control Room server) | wifiscan (JSON list of networks) | wifiset {json} (Wi-Fi + server) | setup (open setup hotspot) | wifireset (forget Wi-Fi)
static void printInfo() {
  HelmetState s;
  { StateLock lock; s = g_state; }
  Serial.println("------------------------------------------------");
  wifiManagerPrint();
  Serial.printf("WiFi %s  MQTT %s  RSSI %d\n", s.wifiConnected ? "OK" : "--",
                s.mqttConnected ? "OK" : "--", s.rssi);
  Serial.printf("Temp %.1f C  Humidity %.0f %%  Heat index %.1f C\n", s.tempC, s.humidity, s.heatIndexC);
  Serial.printf("Gas %u mV  ratio %.3f  R0 %.3f  level %d\n", s.gasRawMv, s.gasRatio,
                sensorsGasR0(), s.gasLevel);
  Serial.printf("GPS fix %d  sat %u  %.6f, %.6f\n", s.gpsFix, s.sats, s.lat, s.lon);
  Serial.printf("Battery %.2f V (%u %%)  MPU %s\n", s.batteryV, s.batteryPct,
                sensorsMpuOk() ? "OK" : "ERROR");
  Serial.printf("Wrist %s  BPM %u  SpO2 %u  flags 0x%02X  bat %u\n",
                s.wristLink ? "OK" : "--", s.bpm, s.spo2, s.vitalFlags, s.wristBattery);
  Serial.printf("Active alarms %u  suspected fall %d\n", s.activeAlarms, s.fallPending);
  Serial.println("------------------------------------------------");
}

// ---- Pairing helpers: "AA:BB:CC:DD:EE:FF" and a 32-character hex key
static bool parseMac(const String &s, uint8_t out[6]) {
  unsigned v[6];
  if (sscanf(s.c_str(), "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
  for (int i = 0; i < 6; i++) { if (v[i] > 255) return false; out[i] = (uint8_t)v[i]; }
  return true;
}
static bool parseKey(const String &s, uint8_t out[16]) {
  if (s.length() != 32) return false;
  for (int i = 0; i < 16; i++) {
    char b[3] = { s[2 * i], s[2 * i + 1], 0 };
    char *end = nullptr;
    long v = strtol(b, &end, 16);
    if (*end) return false;
    out[i] = (uint8_t)v;
  }
  return true;
}
static void macString(const uint8_t m[6], char *out) {
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

// One-line JSON with all helmet data: for tools and the dashboard's USB page.
static void printStatusJson() {
  HelmetState s;
  { StateLock lock; s = g_state; }
  JsonDocument d;
  d["id"] = HELMET_ID;
  d["uptime_s"] = millis() / 1000;
  d["log"] = (bool)g_serialLog;
  {
    uint8_t own[6], peer[6];
    char ownStr[18], peerStr[18];
    espnowOwnMac(own); espnowPeerMac(peer);
    macString(own, ownStr); macString(peer, peerStr);
    d["mac"] = ownStr;
    d["paired"] = espnowPaired();
    d["peer_mac"] = espnowPaired() ? peerStr : "";
  }
  d["wifi"] = s.wifiConnected; d["mqtt"] = s.mqttConnected; d["rssi"] = s.rssi;
  d["ssid"] = wifiManagerSsid(); d["server"] = String(wifiManagerHost()) + ":" + String(wifiManagerPort());
  d["setup_mode"] = wifiManagerInSetup();
  if (!isnan(s.tempC)) d["temp_c"] = s.tempC;
  if (!isnan(s.humidity)) d["humidity"] = s.humidity;
  if (!isnan(s.heatIndexC)) d["heat_index_c"] = s.heatIndexC;
  d["gas_mv"] = s.gasRawMv; d["gas_ratio"] = isnan(s.gasRatio) ? 0 : s.gasRatio; d["gas_level"] = (int)s.gasLevel;
  d["gps_fix"] = s.gpsFix; d["sats"] = s.sats; d["lat"] = s.lat; d["lon"] = s.lon;
  d["battery_v"] = s.batteryV; d["battery_pct"] = s.batteryPct;
  d["mpu_ok"] = sensorsMpuOk();
  d["wrist_link"] = s.wristLink; d["bpm"] = s.bpm; d["spo2"] = s.spo2; d["wrist_battery"] = s.wristBattery;
  d["active_alarms"] = s.activeAlarms; d["fall_pending"] = s.fallPending;
  serializeJson(d, Serial);
  Serial.println();
}

// Scan for 2.4 GHz networks; one line of JSON for the dashboard's USB setup page.
static void printWifiScan() {
  const int n = WiFi.scanNetworks(false, false);
  JsonDocument d;
  JsonArray list = d["scan"].to<JsonArray>();
  for (int i = 0; i < n && list.size() < 20; i++) {
    if (WiFi.channel(i) > 14) continue;                    // the helmet only uses 2.4 GHz
    String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    JsonObject o = list.add<JsonObject>();
    o["ssid"] = ssid; o["rssi"] = WiFi.RSSI(i); o["ch"] = WiFi.channel(i);
    o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  serializeJson(d, Serial);
  Serial.println();
}

static void handleSerial() {
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') { if (line.length() < 255) line += c; continue; }
    line.trim();
    if (line == "info") printInfo();
    else if (line == "cal") { sensorsRequestGasCalibration(); Serial.println("[GAS] calibration started (10 s)"); }
    else if (line == "ack") { StateLock l; g_state.ackRequest = true; }
    else if (line == "sos") { StateLock l; g_state.sosRequest = true; }
    else if (line == "buzz") { StateLock l; g_state.buzzRequestSec = 3; }
    else if (line == "log on") { g_serialLog = true; Serial.println("[LOG] background log lines ON"); }
    else if (line == "log off") { g_serialLog = false; Serial.println("[LOG] background log lines OFF"); }
    else if (line == "log") Serial.println(g_serialLog ? "[LOG] ON (log off to stop)" : "[LOG] OFF (log on to see events)");
    else if (line.startsWith("pair ")) {            // pair <watch MAC> <32 hex key>
      String a = line.substring(5); a.trim();
      int sp = a.indexOf(' ');
      uint8_t mac[6], key[16];
      if (sp > 0 && parseMac(a.substring(0, sp), mac) && parseKey(a.substring(sp + 1), key) && espnowPair(mac, key))
        Serial.printf("[PAIR] paired with watch %s\n", a.substring(0, sp).c_str());
      else
        Serial.println("[PAIR] failed. Usage: pair AA:BB:CC:DD:EE:FF <32 hex characters>");
    }
    else if (line == "unpair") { espnowUnpair(); Serial.println("[PAIR] unpaired: the helmet no longer talks to any watch"); }
    else if (line == "status") printStatusJson();
    else if (line == "wifiscan") printWifiScan();
    else if (line == "buzzstop") { { StateLock l; g_state.buzzStopRequest = true; } buzzerHold(false); Serial.println("[BUZZER] stopped"); }
    else if (line.startsWith("wifiset ")) {         // wifiset {"ssid":"..","pass":"..","host":"..","port":1883}
      JsonDocument d;
      if (deserializeJson(d, line.c_str() + 8) || !wifiManagerSetConfig(d["ssid"] | "", d["pass"] | "", d["host"] | "", d["port"] | 0))
        Serial.println("[WIFI] wifiset failed: need JSON with ssid (max 32), pass (max 64), host, port");
    }
    else if (line == "hold") { buzzerHold(true); Serial.println("[BUZZER] GPIO10 HIGH until `release` (max 10 min)"); }
    else if (line == "release") { buzzerHold(false); Serial.println("[BUZZER] released"); }
    else if (line == "diag") sensorsRequestDiag();
    else if (line == "mpu") { sensorsRequestMpuMonitor(); Serial.println("[MPU] monitor requested"); }
    else if (line.startsWith("server ")) {          // server <ip>[:port]
      String arg = line.substring(7); arg.trim();
      int colon = arg.indexOf(':');
      uint16_t port = colon >= 0 ? (uint16_t)arg.substring(colon + 1).toInt() : 0;
      String host = colon >= 0 ? arg.substring(0, colon) : arg;
      if (!wifiManagerSetServer(host.c_str(), port)) Serial.println("Usage: server <ip>[:port]");
    }
    else if (line == "wifi") wifiManagerPrint();
    else if (line == "setup") wifiManagerEnterSetup();
    else if (line == "wifireset") wifiManagerForget();
    else if (line.length()) Serial.println("Commands: info | diag | mpu | cal | ack | sos | buzz | buzzstop | status | log | pair | unpair | hold | release | wifi | wifiscan | wifiset | server | setup | wifireset");
    line = "";
  }
}

// ------------------------------------------------------------------ Setup --
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== Smart Safety Helmet " HELMET_ID " ===");

  g_stateMutex = xSemaphoreCreateMutex();
  g_alarmQueue = xQueueCreate(24, sizeof(AlarmEvent));

  rgbLedWrite(PIN_RGB_LED, 0, 0, 24);
  alarmsBegin();
  sensorsBegin();
  networkBegin();     // Wi-Fi must start before ESP-NOW
  espnowBegin();

  buzzerBeep(1);      // power-on beep
  xTaskCreate(sensorTask, "sensors", 6144, nullptr, 3, nullptr);
}

// ------------------------------------------------------------------- Loop --
void loop() {
  uint32_t now = millis();

  espnowProcess(now);

  AlarmEvent e;
  while (xQueueReceive(g_alarmQueue, &e, 0) == pdTRUE) {
    espnowSendAlert(e);                    // show on the wrist screen
    if (e.toServer) mqttEnqueueAlarm(e);   // send to the Control Room & phones
  }

  networkLoop(now);

  static uint32_t nextLed = 0;
  if (now >= nextLed) { nextLed = now + 100; ledUpdate(now); }

  handleSerial();
  delay(5);
}
