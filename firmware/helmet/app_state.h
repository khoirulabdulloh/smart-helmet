// =============================================================================
//  State shared between tasks (sensor task <-> network loop)
// =============================================================================
#pragma once
#include <Arduino.h>
#include "protocol.h"

struct HelmetState {
  // --- Helmet sensors (written by the sensor task)
  float    tempC        = NAN;
  float    humidity     = NAN;
  float    heatIndexC   = NAN;
  uint16_t gasRawMv     = 0;     // real MQ-2 AO voltage (mV)
  float    gasRatio     = NAN;   // Rs/R0 (1.0 = clean air)
  GasLevel gasLevel     = GAS_WARMUP;
  bool     gpsFix       = false;
  double   lat          = 0;
  double   lon          = 0;
  uint8_t  sats         = 0;
  float    batteryV     = NAN;
  uint8_t  batteryPct   = 255;   // 255 = unknown
  float    lastImpactG  = 0;

  // --- Wrist device (written by the network loop from ESP-NOW)
  bool     wristLink      = false;
  uint32_t wristLastSeen  = 0;
  uint8_t  bpm            = 0;
  uint8_t  spo2           = 0;
  uint8_t  vitalFlags     = 0;
  uint32_t vitalLastValid = 0;
  uint8_t  wristBattery   = 255;

  // --- Events from the wrist (set by the network loop, consumed by the alarm engine)
  bool     sosRequest        = false;
  bool     fallCancelRequest = false;
  bool     sosCancelRequest  = false;
  uint32_t alarmAckMask      = 0;      // bit n = wearer pressed OK for AlarmCode n

  // --- Commands from the Control Room
  bool     ackRequest        = false;
  uint16_t buzzRequestSec    = 0;
  bool     buzzStopRequest   = false;   // stop the locate/bench buzzer (not an active alarm)

  // --- Connection status (written by the network loop)
  bool     wifiConnected  = false;
  bool     mqttConnected  = false;
  int8_t   rssi           = 0;

  // --- Alarm summary (written by the alarm engine)
  uint8_t  activeAlarms   = 0;
  bool     fallPending    = false;
  uint8_t  fallCountdown  = 0;
};

// Alarm change event: sent from the alarm engine to the network loop
struct AlarmEvent {
  AlarmCode  code;
  Severity   severity;
  AlarmState state;
  uint8_t    countdown;
  float      value;
  uint32_t   uptimeMs;
  uint32_t   epoch;      // 0 when the clock is not synchronised yet
  double     lat, lon;
  bool       gpsFix;
  bool       toServer;   // false = countdown update for the wrist only
};

extern HelmetState       g_state;
extern SemaphoreHandle_t g_stateMutex;
extern QueueHandle_t     g_alarmQueue;   // AlarmEvent

// Lock for the shared state. Hold it as briefly as possible.
struct StateLock {
  StateLock()  { xSemaphoreTake(g_stateMutex, portMAX_DELAY); }
  ~StateLock() { xSemaphoreGive(g_stateMutex); }
};

uint32_t currentEpoch();   // Unix seconds, 0 if not synchronised
