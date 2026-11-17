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

// Pairing (stored in flash; the helmet is unpaired by default)
bool espnowPaired();
void espnowOwnMac(uint8_t out[6]);         // this helmet's Wi-Fi MAC
void espnowPeerMac(uint8_t out[6]);        // the paired watch (zeros if unpaired)
bool espnowPair(const uint8_t mac[6], const uint8_t lmk[16]);
void espnowUnpair();
