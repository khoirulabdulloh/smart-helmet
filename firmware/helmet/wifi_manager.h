// =============================================================================
//  Wi-Fi manager: network settings in flash, station mode, and setup mode.
//
//  Setup mode (no saved Wi-Fi, or the saved Wi-Fi fails for WIFI_FAIL_TO_SETUP_MS):
//   - opens the hotspot "SSH-<HELMET_ID>-Setup" with a captive web page, and
//   - while nobody is connected to that hotspot, hops channels 1-13 and sends a
//     STATUS(SETUP) beacon so the watch can answer with a WIFI_CONFIG packet.
//  Called from the network loop only.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "protocol.h"

struct NetConfig {
  char     ssid[33];
  char     password[65];
  char     host[40];
  uint16_t port;
};

void        wifiManagerBegin();               // load settings, start station or setup mode
void        wifiManagerLoop(uint32_t nowMs);
bool        wifiManagerInSetup();
bool        wifiManagerHasConfig();
const char *wifiManagerSsid();
const char *wifiManagerHost();
uint16_t    wifiManagerPort();
bool        wifiManagerGetConfig(NetConfig &out);   // false if nothing saved

// From the ESP-NOW link (network loop context)
bool        wifiManagerApplyFromWrist(const WifiConfigPkt &pkt);   // true = saved
void        wifiManagerHoldChannel(uint32_t nowMs);                // watch heard: stop hopping a moment

// Serial commands
void        wifiManagerForget();             // erase saved Wi-Fi and enter setup mode
void        wifiManagerEnterSetup();         // enter setup mode, keep saved Wi-Fi
void        wifiManagerPrint();
bool        wifiManagerSetConfig(const char *ssid, const char *password, const char *host, uint16_t port);   // serial `wifiset` (USB setup page)
bool        wifiManagerSetServer(const char *host, uint16_t port);   // serial `server <ip>[:port]`; port 0 = keep
