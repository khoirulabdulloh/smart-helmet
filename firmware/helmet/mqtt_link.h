// =============================================================================
//  Wi-Fi + MQTT to the local Control Room server. Called from the network loop.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "app_state.h"

void networkBegin();                       // Wi-Fi manager + MQTT setup
void networkLoop(uint32_t nowMs);          // keep connections up, send telemetry & alarms
void mqttEnqueueAlarm(const AlarmEvent &e);
