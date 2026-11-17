// System-wide overlay on LVGL's top layer: shown above any open app.
//  - Fall confirmation ("Are you OK?" + countdown + I'M OK)
//  - Helmet alarm cards
//  - Wi-Fi sharing questions (watch <-> helmet)
//  - Short confirmation messages
#include <cstring>
#include "esp_log.h"
#include "ssh_service.hpp"
#include "ssh_sound.hpp"
#include "ssh_ui_common.hpp"

namespace ssh {
namespace {

enum class Mode : uint8_t { None, Fall, Alert, Prompt, Toast };

lv_obj_t *s_root = nullptr;
lv_obj_t *s_countdown = nullptr;
lv_obj_t *s_ok_label = nullptr;
Mode      s_mode = Mode::None;
uint8_t   s_alert_code = 0;
uint32_t  s_seen_alert_seq = 0;
uint32_t  s_seen_prompt_seq = 0;
uint32_t  s_seen_share_seq = 0;
uint32_t  s_toast_until = 0;
int       s_w = 368, s_h = 448;

// ---------------------------------------------------------------- Helpers ---
lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color, int width = 0)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    if (width > 0) {
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, width);
    }
    return l;
}

lv_obj_t *button(lv_obj_t *parent, const char *text, lv_color_t bg, lv_color_t fg, int w, int h,
                 lv_event_cb_t cb, void *user, const lv_font_t *font)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    lv_obj_t *l = label(b, text, font, fg);
    lv_obj_center(l);
    return b;
}

void clearRoot(lv_color_t bg)
{
    lv_obj_clean(s_root);
    s_countdown = nullptr;
    s_ok_label = nullptr;
    lv_obj_set_style_bg_color(s_root, bg, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void hide()
{
    if (s_root) {
        lv_obj_clean(s_root);
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
    s_countdown = nullptr;
    s_ok_label = nullptr;
    s_mode = Mode::None;
    soundStop();
}

// ------------------------------------------------------------------ Pages ---
void onImOk(lv_event_t *)
{
    sendFallCancel();
    if (s_ok_label) {
        lv_label_set_text(s_ok_label, "SENDING...");
    }
}

// The helmet only sends the countdown when it changes, and ESP-NOW packets can be lost, so the
// watch counts down on its own clock and only re-syncs when the helmet is >= 2 s away from it.
uint32_t s_fall_deadline = 0;
uint32_t s_fall_seq = 0;      // last countdown packet already compared with the local clock
uint8_t fallSecondsLeft(uint32_t now)
{
    const int32_t ms = (int32_t)(s_fall_deadline - now);
    return ms <= 0 ? 0 : (uint8_t)((ms + 999) / 1000);
}

void showFall(uint8_t countdown)
{
    s_fall_deadline = lv_tick_get() + (uint32_t)countdown * 1000;
    s_fall_seq = 0;
    clearRoot(colDanger());
    s_mode = Mode::Fall;
    soundStart(SEV_CRITICAL);
    lv_obj_t *t = label(s_root, "FALL DETECTED", &lv_font_montserrat_24, colText());
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    lv_obj_t *q = label(s_root, "Are you OK?", &lv_font_montserrat_34, colText(), s_w - 40);
    lv_obj_align(q, LV_ALIGN_TOP_MID, 0, 80);
    s_countdown = label(s_root, "", &lv_font_montserrat_44, colText());
    lv_label_set_text_fmt(s_countdown, "%u", countdown);
    lv_obj_align(s_countdown, LV_ALIGN_TOP_MID, 0, 150);
    lv_obj_t *b = button(s_root, "I'M OK", colOk(), lv_color_hex(0x000000), s_w - 60, 120, onImOk, nullptr,
                         &lv_font_montserrat_40);
    s_ok_label = lv_obj_get_child(b, 0);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 220);
    lv_obj_t *n = label(s_root, "If you do not press it, the Control Room is alerted.", &lv_font_montserrat_16,
                        colText(), s_w - 40);
    lv_obj_align(n, LV_ALIGN_BOTTOM_MID, 0, -28);
}

// Buttons must not delete themselves inside their own event: hide on the next LVGL cycle
void hideLater() { lv_async_call([](void *) { hide(); }, nullptr); }

void onAlertOk(lv_event_t *)
{
    requestAlarmAck(s_alert_code);     // tell the helmet: silence / close this alarm there too
    hideLater();
}

void showAlert(uint8_t code, const Snapshot &snap)
{
    const AlarmText &t = alarmText(code);
    const bool critical = t.severity == SEV_CRITICAL;
    const lv_color_t fg = critical ? colText() : lv_color_hex(0x000000);
    clearRoot(severityColor(t.severity));
    s_mode = Mode::Alert;
    s_alert_code = code;
    soundStart(t.severity);
    lv_obj_t *w = label(s_root, "WARNING", &lv_font_montserrat_22, fg);
    lv_obj_align(w, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_t *ti = label(s_root, t.title, &lv_font_montserrat_36, fg, s_w - 30);
    lv_obj_align(ti, LV_ALIGN_TOP_MID, 0, 90);
    char value[40];
    alarmValueText(code, snap.alarm_value_x10[code], value, sizeof(value));
    lv_obj_t *v = label(s_root, value, &lv_font_montserrat_24, fg);
    lv_obj_align(v, LV_ALIGN_TOP_MID, 0, 210);
    lv_obj_t *a = label(s_root, t.advice, &lv_font_montserrat_20, fg, s_w - 40);
    lv_obj_align(a, LV_ALIGN_TOP_MID, 0, 255);
    lv_obj_t *b = button(s_root, "OK", critical ? lv_color_hex(0x000000) : colText(),
                         critical ? colText() : lv_color_hex(0x000000), 200, 70, onAlertOk, nullptr,
                         &lv_font_montserrat_28);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -30);
}

void onPromptYes(lv_event_t *) { answerPrompt(true);  hideLater(); }
void onPromptNo(lv_event_t *)  { answerPrompt(false); hideLater(); }

void showPrompt(const Snapshot &snap)
{
    clearRoot(lv_color_hex(0x101417));
    s_mode = Mode::Prompt;
    const bool share = snap.prompt == WifiPrompt::ShareToHelmet;
    lv_obj_t *t = label(s_root, share ? "Helmet needs Wi-Fi" : "Join helmet Wi-Fi?", &lv_font_montserrat_28,
                        colText(), s_w - 30);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 50);
    char text[120];
    if (share) {
        snprintf(text, sizeof(text), "Share this watch's Wi-Fi \"%s\" with your helmet?", snap.prompt_ssid);
    } else {
        snprintf(text, sizeof(text), "Your helmet uses \"%s\". Connect this watch to it?", snap.prompt_ssid);
    }
    lv_obj_t *d = label(s_root, text, &lv_font_montserrat_22, colText(), s_w - 40);
    lv_obj_align(d, LV_ALIGN_TOP_MID, 0, 130);
    lv_obj_t *n = label(s_root, "Sent only over the encrypted helmet link.", &lv_font_montserrat_16,
                        colMuted(), s_w - 40);
    lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 240);
    lv_obj_t *yes = button(s_root, share ? "Share" : "Connect", colOk(), lv_color_hex(0x000000), s_w - 80, 70,
                           onPromptYes, nullptr, &lv_font_montserrat_28);
    lv_obj_align(yes, LV_ALIGN_BOTTOM_MID, 0, -110);
    lv_obj_t *no = button(s_root, "Not now", colCard(), colText(), s_w - 80, 60, onPromptNo, nullptr,
                          &lv_font_montserrat_22);
    lv_obj_align(no, LV_ALIGN_BOTTOM_MID, 0, -32);
}

void showToast(const char *text, uint32_t now)
{
    clearRoot(lv_color_hex(0x0F2A18));
    s_mode = Mode::Toast;
    s_toast_until = now + 3000;
    lv_obj_t *l = label(s_root, text, &lv_font_montserrat_26, colText(), s_w - 40);
    lv_obj_center(l);
}

// ------------------------------------------------------------------ Timer ---
void tick(lv_timer_t *)
{
    Snapshot snap;
    if (!snapshot(snap)) {
        return;
    }
    const uint32_t now = lv_tick_get();

    // 1) Fall confirmation has top priority
    const bool fall_pending = snap.alarm_state[ALARM_FALL_DETECTED] == ALARM_STATE_PENDING;
    if (fall_pending) {
        if (s_mode != Mode::Fall) {
            showFall(snap.fall_countdown);
        } else if (s_countdown) {
            const uint8_t shown = fallSecondsLeft(now);
            if (snap.fall_countdown_seq != s_fall_seq &&
                    (snap.fall_countdown > shown + 1 || snap.fall_countdown + 1 < shown)) {
                s_fall_deadline = now + (uint32_t)snap.fall_countdown * 1000;   // helmet is the authority
            }
            s_fall_seq = snap.fall_countdown_seq;
            lv_label_set_text_fmt(s_countdown, "%u", fallSecondsLeft(now));
            if (s_ok_label && !snap.fall_cancel_pending &&
                    strcmp(lv_label_get_text(s_ok_label), "I'M OK") != 0) {
                lv_label_set_text(s_ok_label, "I'M OK");
            }
        }
        s_seen_alert_seq = snap.alert_seq;
        return;
    }
    if (s_mode == Mode::Fall) {
        if (snap.alarm_state[ALARM_FALL_DETECTED] == ALARM_STATE_ACTIVE) {
            showAlert(ALARM_FALL_DETECTED, snap);     // not cancelled: fall confirmed
        } else {
            hide();                                   // cancelled or acknowledged
        }
    }

    // 2) New helmet alarm
    if (snap.alert_seq != s_seen_alert_seq) {
        s_seen_alert_seq = snap.alert_seq;
        const uint8_t code = snap.last_alert_code;
        if (snap.last_alert_state == ALARM_STATE_ACTIVE && code != ALARM_SOS && code != ALARM_NONE) {
            const bool replace = s_mode == Mode::None || s_mode == Mode::Toast || s_mode == Mode::Prompt ||
                                 (s_mode == Mode::Alert &&
                                  alarmText(code).severity >= alarmText(s_alert_code).severity);
            if (replace) {
                showAlert(code, snap);
            }
        } else if (snap.last_alert_state == ALARM_STATE_CLEARED && s_mode == Mode::Alert && code == s_alert_code) {
            hide();
        }
    }

    // 3) Wi-Fi question
    if (snap.prompt != WifiPrompt::None && snap.prompt_seq != s_seen_prompt_seq &&
            (s_mode == Mode::None || s_mode == Mode::Toast)) {
        s_seen_prompt_seq = snap.prompt_seq;
        showPrompt(snap);
    } else if (s_mode == Mode::Prompt && snap.prompt == WifiPrompt::None) {
        hide();
    }

    // 4) Confirmation that the helmet saved our Wi-Fi
    if (snap.share_result_seq != s_seen_share_seq) {
        s_seen_share_seq = snap.share_result_seq;
        if (s_mode == Mode::None) {
            showToast("Helmet received the Wi-Fi", now);
        }
    }
    if (s_mode == Mode::Toast && (int32_t)(now - s_toast_until) >= 0) {
        hide();
    }
}

} // namespace

void overlayInit()
{
    if (s_root != nullptr) {
        return;
    }
    lv_display_t *disp = lv_display_get_default();
    s_w = lv_display_get_horizontal_resolution(disp);
    s_h = lv_display_get_vertical_resolution(disp);
    s_root = lv_obj_create(lv_display_get_layer_top(disp));
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, s_w, s_h);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);          // block touches to the app below
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_GESTURE_BUBBLE);  // no launcher gestures while shown
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_timer_create(tick, 200, nullptr);
    ESP_LOGI("SSH:overlay", "Overlay ready");
    screenInit();
}

bool overlayActive()
{
    return s_mode != Mode::None;
}

} // namespace ssh
