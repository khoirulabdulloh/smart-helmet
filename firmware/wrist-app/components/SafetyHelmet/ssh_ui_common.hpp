// =============================================================================
//  Shared UI texts and colours (app screen + overlay). Montserrat fonts only
//  contain ASCII, so no special characters (degree sign, dashes) in strings.
// =============================================================================
#pragma once
#include <cstdio>
#include "lvgl.h"
#include "ssh_protocol.h"

namespace ssh {

struct AlarmText {
    const char *title;
    const char *advice;
    Severity    severity;
};

inline const AlarmText &alarmText(uint8_t code)
{
    static const AlarmText T[ALARM_COUNT] = {
        {"", "", SEV_LOW},
        {"FALL DETECTED",        "The Control Room has been alerted.",      SEV_CRITICAL},
        {"HARD IMPACT",          "Check that you are OK.",                  SEV_HIGH},
        {"SOS ACTIVE",           "Help is being alerted.",                  SEV_CRITICAL},
        {"GAS WARNING",          "Move away from the gas or smoke.",        SEV_HIGH},
        {"GAS DANGER",           "LEAVE THE AREA NOW!",                     SEV_CRITICAL},
        {"HEAT STRESS",          "Rest in the shade and drink water.",      SEV_HIGH},
        {"ABNORMAL HEART RATE",  "Stop working and sit down.",              SEV_HIGH},
        {"LOW BLOOD OXYGEN",     "Stop and get to fresh air.",              SEV_CRITICAL},
        {"WATCH DISCONNECTED",   "Keep the watch near the helmet.",         SEV_MEDIUM},
        {"HELMET BATTERY LOW",   "Charge the helmet soon.",                 SEV_LOW},
        {"HELMET BATTERY CRITICAL", "Charge the helmet now.",               SEV_MEDIUM},
        {"WATCH BATTERY LOW",    "Charge the watch soon.",                  SEV_LOW},
        {"WATCH BATTERY CRITICAL", "Charge the watch now.",                 SEV_MEDIUM},
    };
    return T[code < ALARM_COUNT ? code : 0];
}

inline lv_color_t severityColor(Severity s)
{
    switch (s) {
    case SEV_CRITICAL: return lv_color_hex(0xE62828);
    case SEV_HIGH:     return lv_color_hex(0xFFAA00);
    case SEV_MEDIUM:   return lv_color_hex(0xDCC800);
    default:           return lv_color_hex(0x3C8CFF);
    }
}

inline void alarmValueText(uint8_t code, int16_t v, char *buf, size_t n)
{
    buf[0] = 0;
    switch (code) {
    case ALARM_HEAT_STRESS:   snprintf(buf, n, "Heat index %.1f C", v / 10.0f); break;
    case ALARM_HR_ABNORMAL:   snprintf(buf, n, "%d BPM", v / 10); break;
    case ALARM_SPO2_LOW:      snprintf(buf, n, "SpO2 %d %%", v / 10); break;
    case ALARM_IMPACT:
    case ALARM_FALL_DETECTED: snprintf(buf, n, "Impact %.1f g", v / 10.0f); break;
    case ALARM_BATTERY_LOW: case ALARM_BATTERY_CRITICAL:
    case ALARM_WRIST_BATTERY_LOW: case ALARM_WRIST_BATTERY_CRITICAL:
        snprintf(buf, n, "%d %%", v / 10); break;
    default: break;
    }
}

// Colours
inline lv_color_t colBg()     { return lv_color_hex(0x000000); }
inline lv_color_t colCard()   { return lv_color_hex(0x1C1E24); }
inline lv_color_t colText()   { return lv_color_hex(0xF0F0F0); }
inline lv_color_t colMuted()  { return lv_color_hex(0x969BA5); }
inline lv_color_t colOk()     { return lv_color_hex(0x28C85A); }
inline lv_color_t colWarn()   { return lv_color_hex(0xFFAA00); }
inline lv_color_t colDanger() { return lv_color_hex(0xE62828); }
inline lv_color_t colHeart()  { return lv_color_hex(0xFF465A); }
inline lv_color_t colInfo()   { return lv_color_hex(0x3C8CFF); }

void overlayInit();     // call once from app_main inside the LVGL lock, after the phone is created
bool overlayActive();   // an alarm, fall question or Wi-Fi question is on screen
void screenInit();      // screen sleep manager (called by overlayInit)

} // namespace ssh
