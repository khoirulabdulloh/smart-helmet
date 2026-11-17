// =============================================================================
//  Smart Safety Helmet background service (runs while any app is open):
//   - vitals from the MAX30102 + stillness from the IMU
//   - encrypted ESP-NOW link with the paired helmet (heartbeat, vitals, SOS,
//     "I'm OK", helmet status and alarms)
//   - Wi-Fi sharing in both directions (watch <-> helmet)
//  The UI (app screen + overlay) reads a Snapshot and calls the request functions.
// =============================================================================
#pragma once
#include <cstdint>
#include "esp_err.h"
#include "ssh_protocol.h"
#include "ssh_vitals.hpp"

namespace ssh {

enum class SosState : uint8_t { Idle, Sending, Sent };
enum class WifiPrompt : uint8_t { None, ShareToHelmet, UseHelmetWifi };

struct Snapshot {
    VitalsData vitals;

    // Radio / link
    bool     radio_on = false;          // Wi-Fi switched on in Settings (needed for ESP-NOW)
    bool     espnow_ready = false;
    bool     link = false;              // helmet heard within the timeout
    uint8_t  channel = 0;
    uint8_t  watch_mac[6] = {};
    bool     paired = false;            // a helmet is paired (unpaired by default)
    uint8_t  helmet_mac[6] = {};        // the paired helmet

    // Watch Wi-Fi + battery (from Waveshare's system_status)
    bool     wifi_connected = false;
    char     wifi_ssid[33] = {};
    int      battery = -1;              // %, -1 unknown
    bool     charging = false;

    // From the helmet
    bool      have_status = false;
    StatusPkt status = {};
    uint8_t   alarm_state[ALARM_COUNT] = {};
    int16_t   alarm_value_x10[ALARM_COUNT] = {};
    uint8_t   fall_countdown = 0;
    uint32_t  fall_countdown_seq = 0;   // +1 for every countdown packet received from the helmet
    uint32_t  alert_seq = 0;            // +1 for every ALERT packet
    uint8_t   last_alert_code = 0;
    uint8_t   last_alert_state = 0;

    // Actions in progress
    SosState  sos = SosState::Idle;
    bool      fall_cancel_pending = false;
    bool      sos_cancel_pending = false;   // cancelling an SOS (repeated until the helmet confirms)
    bool      sharing_wifi = false;     // sending our Wi-Fi to the helmet
    uint32_t  share_result_seq = 0;     // +1 when the helmet confirmed our Wi-Fi

    // Question for the wearer (shown by the overlay)
    WifiPrompt prompt = WifiPrompt::None;
    char       prompt_ssid[33] = {};
    uint32_t   prompt_seq = 0;
};

esp_err_t start();                  // call once from app_main, after the display/BSP are up
bool      snapshot(Snapshot &out);

void requestSos();
void requestWake();                 // wake the screen (serial command)
bool pairWith(const uint8_t mac[6], const uint8_t lmk[16]);   // pair with a helmet (saved in flash)
void unpair();                      // forget the helmet
void consoleStart();                // serial console on the USB port (ssh_console.cpp)
void requestAlarmAck(uint8_t code);   // wearer pressed OK on an alarm card
void requestSosCancel();    // wearer holds the cancel button after an SOS
void sendFallCancel();
void shareWifiWithHelmet();         // manual "send Wi-Fi to helmet"
void answerPrompt(bool yes);
void turnRadioOn();                 // switch Wi-Fi on (Settings state) so ESP-NOW can run
bool consumeWakeRequest();          // true once after a wrist raise (screen manager wakes the screen)
bool consumeButtonPress();          // true once after a BOOT/PWR short press (screen manager toggles)

} // namespace ssh
