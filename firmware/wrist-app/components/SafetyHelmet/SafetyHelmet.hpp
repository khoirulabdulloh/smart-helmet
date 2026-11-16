// =============================================================================
//  "Safety Helmet" app for the Waveshare ESP32-S3-Touch-AMOLED-1.8 Brookesia
//  launcher. The background service (ssh_service) keeps running when the app is
//  closed; this class is only the screen.
// =============================================================================
#pragma once

#include "lvgl.h"
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {

class SafetyHelmet : public systems::phone::App {
public:
    static SafetyHelmet *requestInstance(bool use_status_bar = false, bool use_navigation_bar = false);
    ~SafetyHelmet() override;

protected:
    SafetyHelmet(bool use_status_bar, bool use_navigation_bar);

    bool run() override;
    bool back() override;
    bool close() override;
    bool pause() override;
    bool resume() override;

private:
    static SafetyHelmet *_instance;
    static void timerCb(lv_timer_t *t);
    static void sosEventCb(lv_event_t *e);
    static void shareCb(lv_event_t *e);
    static void radioCb(lv_event_t *e);

    void createUi();
    void updateUi();
    void releaseUi();

    lv_timer_t *_timer = nullptr;
    lv_obj_t *_link_dot = nullptr, *_link_label = nullptr, *_battery_label = nullptr;
    lv_obj_t *_bpm_value = nullptr, *_spo2_value = nullptr, *_hint = nullptr;
    lv_obj_t *_sos_btn = nullptr, *_sos_label = nullptr, *_sos_bar = nullptr;
    lv_obj_t *_env_label = nullptr, *_gas_label = nullptr, *_helmet_label = nullptr, *_alarm_label = nullptr;
    lv_obj_t *_info_label = nullptr, *_share_btn = nullptr, *_radio_btn = nullptr;
    uint32_t _sos_hold_start = 0;
};

} // namespace esp_brookesia::apps
