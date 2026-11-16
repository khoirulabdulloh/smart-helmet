// =============================================================================
//  ESP-NOW link helmet <-> wrist device. Called from the network loop.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "app_state.h"

bool espnowBegin();                        // call AFTER WiFi.mode(WIFI_STA)
void espnowProcess(uint32_t nowMs);        // handle incoming packets + send STATUS periodically
void espnowSendAlert(const AlarmEvent &e);
void espnowSendSetupBeacon();              // STATUS with STATUS_FLAG_SETUP on the current channel
