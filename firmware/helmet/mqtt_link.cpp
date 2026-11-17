#include "mqtt_link.h"
#include "serial_log.h"
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include "config.h"
#include "alarms.h"
#include "sensors.h"
#include "wifi_manager.h"

static WiFiClient   s_net;
static PubSubClient s_mqtt(s_net);

static String s_topicTelemetry, s_topicAlarm, s_topicStatus, s_topicCmd;
static uint32_t s_nextTelemetry = 0;
static uint32_t s_nextMqttTry = 0;
static bool     s_timeConfigured = false;

// ---------------------------------------------------- Outgoing alarm queue --
// Alarms are queued and sent once MQTT is connected (not lost when Wi-Fi drops).
static const int OUTBOX_SIZE = 32;
static AlarmEvent s_outbox[OUTBOX_SIZE];
static int s_outHead = 0, s_outCount = 0;

void mqttEnqueueAlarm(const AlarmEvent &e) {
  if (s_outCount == OUTBOX_SIZE) {               // full: drop the oldest
    s_outHead = (s_outHead + 1) % OUTBOX_SIZE;
    s_outCount--;
  }
  s_outbox[(s_outHead + s_outCount) % OUTBOX_SIZE] = e;
  s_outCount++;
}

static bool publishAlarm(const AlarmEvent &e) {
  JsonDocument doc;
  doc["id"] = HELMET_ID;
  doc["ts"] = e.epoch;
  doc["uptime_ms"] = e.uptimeMs;
  doc["code"] = alarmCodeName(e.code);
  doc["severity"] = severityName(e.severity);
  doc["state"] = alarmStateName(e.state);
  doc["value"] = e.value;
  doc["gps_fix"] = e.gpsFix;
  if (e.gpsFix) {
    doc["lat"] = serialized(String(e.lat, 6));
    doc["lon"] = serialized(String(e.lon, 6));
  }
  char buf[384];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  return s_mqtt.publish(s_topicAlarm.c_str(), (const uint8_t *)buf, n, false);
}

static void flushOutbox() {
  while (s_outCount > 0 && s_mqtt.connected()) {
    if (!publishAlarm(s_outbox[s_outHead])) break;
    s_outHead = (s_outHead + 1) % OUTBOX_SIZE;
    s_outCount--;
  }
}

// -------------------------------------------------------------- Telemetry --
static void publishTelemetry() {
  HelmetState s;
  { StateLock lock; s = g_state; }

  JsonDocument doc;
  doc["id"] = HELMET_ID;
  doc["ts"] = currentEpoch();
  doc["uptime_ms"] = millis();
  if (!isnan(s.tempC))      doc["temp"] = s.tempC;
  if (!isnan(s.humidity))   doc["hum"] = s.humidity;
  if (!isnan(s.heatIndexC)) doc["heat_index"] = serialized(String(s.heatIndexC, 1));
  doc["gas_mv"] = s.gasRawMv;
  if (!isnan(s.gasRatio))   doc["gas_ratio"] = serialized(String(s.gasRatio, 3));
  static const char *GAS_NAMES[] = {"warmup", "normal", "warning", "danger"};
  doc["gas_level"] = GAS_NAMES[s.gasLevel];
  doc["gps_fix"] = s.gpsFix;
  doc["sats"] = s.sats;
  if (s.gpsFix) {
    doc["lat"] = serialized(String(s.lat, 6));
    doc["lon"] = serialized(String(s.lon, 6));
  }
  doc["wrist_link"] = s.wristLink;
  if (s.wristLink) {
    doc["bpm"] = s.bpm;
    doc["spo2"] = s.spo2;
    doc["vital_valid"] = (s.vitalFlags & VITAL_FLAG_VALID) != 0;
    doc["vital_still"] = (s.vitalFlags & VITAL_FLAG_STILL) != 0;
    if (s.wristBattery != 255) doc["bat_wrist"] = s.wristBattery;
  }
  if (s.batteryPct != 255) {
    doc["bat_helmet"] = s.batteryPct;
    doc["bat_v"] = serialized(String(s.batteryV, 2));
  }
  doc["mpu_ok"] = sensorsMpuOk();
  doc["active_alarms"] = s.activeAlarms;
  doc["fall_pending"] = s.fallPending;
  doc["rssi"] = s.rssi;

  char buf[640];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  s_mqtt.publish(s_topicTelemetry.c_str(), (const uint8_t *)buf, n, false);
}

// --------------------------------------------- Commands from the Control Room
// {"cmd":"ack"} | {"cmd":"buzz","seconds":5} | {"cmd":"buzz_stop"} | {"cmd":"calibrate_gas"}
static void onMessage(char *topic, byte *payload, unsigned int len) {
  JsonDocument doc;
  if (deserializeJson(doc, payload, len)) {
    LOG_PRINTLN("[MQTT] invalid command (not JSON)");
    return;
  }
  const char *cmd = doc["cmd"] | "";
  LOG_PRINTF("[MQTT] command: %s\n", cmd);

  if (strcmp(cmd, "ack") == 0) {
    StateLock lock;
    g_state.ackRequest = true;
  } else if (strcmp(cmd, "buzz") == 0) {
    StateLock lock;
    g_state.buzzRequestSec = constrain((int)(doc["seconds"] | 5), 1, 60);
  } else if (strcmp(cmd, "buzz_stop") == 0) {
    StateLock lock;
    g_state.buzzStopRequest = true;
  } else if (strcmp(cmd, "calibrate_gas") == 0) {
    sensorsRequestGasCalibration();
  }
}

static void mqttConnect() {
  // Server comes from flash (setup page / watch); re-read every attempt in case it changed
  s_mqtt.setServer(wifiManagerHost(), wifiManagerPort());
  LOG_PRINTF("[MQTT] connecting to %s:%u ...\n", wifiManagerHost(), wifiManagerPort());
  bool ok = s_mqtt.connect(HELMET_ID, MQTT_USER, MQTT_PASSWORD,
                           s_topicStatus.c_str(), 1, true, "offline");   // Last Will
  if (ok) {
    LOG_PRINTLN("[MQTT] connected");
    s_mqtt.publish(s_topicStatus.c_str(), "online", true);
    s_mqtt.subscribe(s_topicCmd.c_str(), 1);
  } else {
    LOG_PRINTF("[MQTT] failed, state=%d\n", s_mqtt.state());
  }
}

// ----------------------------------------------------------------- Public --
void networkBegin() {
  String root = String(MQTT_TOPIC_ROOT) + HELMET_ID;
  s_topicTelemetry = root + "/telemetry";
  s_topicAlarm     = root + "/alarm";
  s_topicStatus    = root + "/status";
  s_topicCmd       = root + "/cmd";

  // Wi-Fi (station 2.4 GHz, or setup hotspot) is handled by the Wi-Fi manager
  wifiManagerBegin();

  s_mqtt.setCallback(onMessage);
  s_mqtt.setBufferSize(768);
  s_mqtt.setKeepAlive(15);
  s_mqtt.setSocketTimeout(3);
  s_net.setConnectionTimeout(3000);   // limit blocking when the server is unreachable
}

void networkLoop(uint32_t now) {
  wifiManagerLoop(now);
  bool wifi = !wifiManagerInSetup() && WiFi.status() == WL_CONNECTED;
  if (!wifi && s_mqtt.connected()) s_mqtt.disconnect();
  {
    StateLock lock;
    if (wifi != g_state.wifiConnected) {
      LOG_PRINTF("[WiFi] %s\n", wifi ? "connected" : "disconnected");
      if (wifi) LOG_PRINTF("[WiFi] IP %s, channel %d\n",
                              WiFi.localIP().toString().c_str(), (int)WiFi.channel());
    }
    g_state.wifiConnected = wifi;
    g_state.mqttConnected = s_mqtt.connected();
    g_state.rssi = wifi ? WiFi.RSSI() : 0;
  }

  if (!wifi) return;

  if (!s_timeConfigured) {
    configTime(0, 0, NTP_SERVER);
    s_timeConfigured = true;
  }

  if (!s_mqtt.connected()) {
    if (now >= s_nextMqttTry) {
      s_nextMqttTry = now + MQTT_RETRY_MS;
      mqttConnect();
    }
    return;
  }

  s_mqtt.loop();
  flushOutbox();

  if (now >= s_nextTelemetry) {
    s_nextTelemetry = now + TELEMETRY_INTERVAL_MS;
    publishTelemetry();
  }
}
