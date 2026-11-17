// =============================================================================
//  Alarm engine + buzzer patterns. All functions are called from the sensor task.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "protocol.h"
#include "sensors.h"

void        alarmsBegin();
void        alarmsHandleFallEvent(const FallEvent &evt, uint32_t nowMs);
void        alarmsUpdate(uint32_t nowMs);   // evaluate conditions, call at ~10 Hz
void        buzzerUpdate(uint32_t nowMs);   // buzzer pattern, call at ~100 Hz
void        buzzerBeep(uint8_t count);      // short beeps (info)
void        buzzerHold(bool on);            // bench test: GPIO10 stays HIGH (max 10 min)
void        buzzerLocate(uint16_t seconds); // "locate helmet" sound from the Control Room

const char *alarmCodeName(AlarmCode code);
const char *severityName(Severity sev);
const char *alarmStateName(AlarmState st);
Severity    alarmSeverity(AlarmCode code);
