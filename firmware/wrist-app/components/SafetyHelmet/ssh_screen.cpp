// Screen sleep manager.
//  - Screen off (brightness 0) after SSH_SCREEN_OFF_MS without a touch. Only the screen
//    sleeps: the service keeps measuring and talking to the helmet.
//  - Wake on: a tap (swallowed by a transparent catcher so it cannot press anything),
//    a wrist raise (from the service), or anything shown by the overlay (alarms, fall
//    question, Wi-Fi question). The screen stays on while the overlay is shown.
//  - The brightness chosen in Settings is restored: every bsp_display_brightness_set()
//    call in the firmware is routed through __wrap_bsp_display_brightness_set (linker
//    --wrap, see CMakeLists.txt), which remembers the last non-zero value.
#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "ssh_config.h"
#include "ssh_service.hpp"
#include "ssh_ui_common.hpp"

extern "C" esp_err_t __real_bsp_display_brightness_set(int brightness_percent);

namespace {
const char *TAG = "SSH:screen";
volatile int  s_user_brightness = 70;      // firmware default at boot (main.cpp sets 70)
volatile bool s_off = false;
lv_obj_t     *s_catcher = nullptr;
uint32_t      s_off_at = 0;
} // namespace

extern "C" esp_err_t __wrap_bsp_display_brightness_set(int brightness_percent)
{
    if (brightness_percent > 0) {
        s_user_brightness = brightness_percent;
        s_off = false;                        // someone (e.g. Settings) switched it on
    }
    return __real_bsp_display_brightness_set(brightness_percent);
}

namespace ssh {
namespace {

void screenOn(const char *why)
{
    if (!s_off) {
        return;
    }
    s_off = false;
    __real_bsp_display_brightness_set(s_user_brightness);
    lv_display_trigger_activity(nullptr);     // restart the inactivity timer
    ESP_LOGI(TAG, "Screen on (%s)", why);
}

void screenOff(const char *why)
{
    if (s_off) {
        return;
    }
    s_off = true;
    s_off_at = lv_tick_get();
    __real_bsp_display_brightness_set(0);
    if (s_catcher) {
        lv_obj_remove_flag(s_catcher, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_catcher);
    }
    ESP_LOGI(TAG, "Screen off (%s)", why);
}

// The first touch on a dark screen only wakes it; the press never reaches the widgets below
void catcherEvent(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        screenOn("tap");
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        lv_obj_add_flag(s_catcher, LV_OBJ_FLAG_HIDDEN);
    }
}

void tick(lv_timer_t *)
{
    const bool overlay = overlayActive();
    const bool wrist = consumeWakeRequest();
    const bool button = consumeButtonPress();

    // BOOT / PWR short press toggles the screen (but never hides an alarm or question)
    if (button) {
        if (s_off) {
            screenOn("button");
            if (s_catcher) {
                lv_obj_add_flag(s_catcher, LV_OBJ_FLAG_HIDDEN);
            }
        } else if (!overlay) {
            screenOff("button");
        }
        return;
    }

    if (s_off) {
        // Any touch anywhere resets LVGL's inactivity timer, even if Brookesia's gesture layer
        // (which it moves to the front) receives the press instead of our catcher.
        const bool touched = lv_display_get_inactive_time(nullptr) < 400 &&
                             lv_tick_elaps(s_off_at) > 600;
        if (touched) {
            screenOn("tap");
            return;                               // catcher hides itself on release
        }
        if (s_catcher) {
            lv_obj_move_foreground(s_catcher);    // stay above layers others move to the front
        }
        if (overlay) {
            screenOn("alarm or question");
            lv_obj_add_flag(s_catcher, LV_OBJ_FLAG_HIDDEN);   // let the overlay buttons work at once
        } else if (wrist) {
            screenOn("wrist raise");
            lv_obj_add_flag(s_catcher, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    if (overlay) {
        lv_display_trigger_activity(nullptr);  // never sleep while an alarm/question is shown
        return;
    }
    if (lv_display_get_inactive_time(nullptr) >= (uint32_t)SSH_SCREEN_OFF_MS) {
        screenOff("no touch for 30 s");
    }
}

} // namespace

void screenInit()
{
#if SSH_SCREEN_SLEEP_ENABLED
    lv_display_t *disp = lv_display_get_default();
    s_catcher = lv_obj_create(lv_display_get_layer_top(disp));
    lv_obj_remove_style_all(s_catcher);
    lv_obj_set_size(s_catcher, lv_display_get_horizontal_resolution(disp), lv_display_get_vertical_resolution(disp));
    lv_obj_add_flag(s_catcher, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_catcher, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_catcher, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s_catcher, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_catcher, catcherEvent, LV_EVENT_ALL, nullptr);
    lv_timer_create(tick, 200, nullptr);
    ESP_LOGI(TAG, "Screen sleep after %d s, wake on tap%s%s and alarms", SSH_SCREEN_OFF_MS / 1000,
             SSH_WRIST_WAKE_ENABLED ? ", wrist raise" : "",
             (SSH_BOOT_BUTTON_ENABLED || SSH_PWR_BUTTON_ENABLED) ? ", BOOT/PWR button (toggle)" : "");
#endif
}

} // namespace ssh
