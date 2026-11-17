#include "SafetyHelmet.hpp"

#include <cstdio>
#include <cstring>
#include "esp_brookesia.hpp"
#include "esp_lib_utils.h"
#include "ssh_config.h"
#include "ssh_service.hpp"
#include "ssh_ui_common.hpp"

#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "BS:SafetyHelmet"

LV_IMG_DECLARE(img_app_safety_helmet);

namespace esp_brookesia::apps {

using namespace ssh;

namespace {
constexpr char APP_NAME[] = "Safety Helmet";

// Set a label only when the text changes (avoids redrawing every tick)
void setText(lv_obj_t *l, const char *text)
{
    if (l && strcmp(lv_label_get_text(l), text) != 0) {
        lv_label_set_text(l, text);
    }
}

lv_obj_t *card(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_width(c, lv_pct(100));
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, colCard(), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 16, 0);
    lv_obj_set_style_pad_all(c, 12, 0);
    lv_obj_set_style_pad_row(c, 6, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

lv_obj_t *text(lv_obj_t *parent, const char *t, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

lv_obj_t *vitalTile(lv_obj_t *parent, const char *name, const char *unit, lv_color_t accent, lv_obj_t **value)
{
    lv_obj_t *c = card(parent);
    lv_obj_set_flex_grow(c, 1);
    lv_obj_set_width(c, 0);
    lv_obj_set_style_pad_row(c, 0, 0);
    text(c, name, &lv_font_montserrat_18, accent);
    *value = text(c, "--", &lv_font_montserrat_44, colText());
    text(c, unit, &lv_font_montserrat_14, colMuted());
    return c;
}

lv_obj_t *smallButton(lv_obj_t *parent, const char *t, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_width(b, lv_pct(100));
    lv_obj_set_height(b, 52);
    lv_obj_set_style_radius(b, 14, 0);
    lv_obj_set_style_bg_color(b, colInfo(), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *l = text(b, t, &lv_font_montserrat_18, colText());
    lv_obj_center(l);
    return b;
}
} // namespace

SafetyHelmet *SafetyHelmet::_instance = nullptr;

SafetyHelmet *SafetyHelmet::requestInstance(bool use_status_bar, bool use_navigation_bar)
{
    if (_instance == nullptr) {
        _instance = new SafetyHelmet(use_status_bar, use_navigation_bar);
    }
    return _instance;
}

SafetyHelmet::SafetyHelmet(bool use_status_bar, bool use_navigation_bar)
    : App(APP_NAME, &img_app_safety_helmet, true, use_status_bar, use_navigation_bar)
{
}

SafetyHelmet::~SafetyHelmet() = default;

// ------------------------------------------------------------------- UI -----
void SafetyHelmet::createUi()
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, colBg(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

    const lv_area_t area = getVisualArea();
    lv_obj_t *col = lv_obj_create(screen);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, area.x1, area.y1);
    lv_obj_set_size(col, lv_area_get_width(&area), lv_area_get_height(&area));
    lv_obj_set_style_pad_all(col, 12, 0);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);

    // Header: link state + watch battery
    lv_obj_t *head = lv_obj_create(col);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 8, 0);
    _link_dot = lv_obj_create(head);
    lv_obj_remove_style_all(_link_dot);
    lv_obj_set_size(_link_dot, 14, 14);
    lv_obj_set_style_radius(_link_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(_link_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(_link_dot, colDanger(), 0);
    _link_label = text(head, "Searching for helmet...", &lv_font_montserrat_18, colWarn());
    lv_obj_set_flex_grow(_link_label, 1);
    _battery_label = text(head, "", &lv_font_montserrat_18, colText());

    // Vitals
    lv_obj_t *row = lv_obj_create(col);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 10, 0);
    vitalTile(row, "BPM", "beats/min", colHeart(), &_bpm_value);
    vitalTile(row, "SpO2", "% oxygen", colInfo(), &_spo2_value);
    _hint = text(col, "Measuring...", &lv_font_montserrat_16, colMuted());

    // SOS: press and hold
    _sos_btn = lv_button_create(col);
    lv_obj_set_size(_sos_btn, lv_pct(100), 76);
    lv_obj_set_style_radius(_sos_btn, 18, 0);
    lv_obj_set_style_bg_color(_sos_btn, colDanger(), 0);
    lv_obj_set_style_shadow_width(_sos_btn, 0, 0);
    lv_obj_remove_flag(_sos_btn, LV_OBJ_FLAG_SCROLL_CHAIN);  // holding must not scroll the page
    lv_obj_remove_flag(_sos_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    _sos_bar = lv_bar_create(_sos_btn);
    lv_obj_set_size(_sos_bar, lv_pct(100), 8);
    lv_obj_align(_sos_bar, LV_ALIGN_BOTTOM_MID, 0, 4);
    lv_bar_set_range(_sos_bar, 0, SSH_SOS_HOLD_MS);
    lv_obj_set_style_bg_color(_sos_bar, lv_color_hex(0x6E0000), LV_PART_MAIN);
    lv_obj_set_style_bg_color(_sos_bar, colText(), LV_PART_INDICATOR);
    lv_obj_add_flag(_sos_bar, LV_OBJ_FLAG_HIDDEN);
    _sos_label = text(_sos_btn, "SOS  (hold 3 s)", &lv_font_montserrat_26, colText());
    lv_obj_align(_sos_label, LV_ALIGN_CENTER, 0, -4);
    lv_obj_add_event_cb(_sos_btn, sosEventCb, LV_EVENT_ALL, this);

    // Helmet status
    lv_obj_t *hc = card(col);
    text(hc, "HELMET", &lv_font_montserrat_14, colMuted());
    _env_label = text(hc, "Temp --   Humidity --", &lv_font_montserrat_18, colText());
    _gas_label = text(hc, "Gas: --", &lv_font_montserrat_18, colMuted());
    _helmet_label = text(hc, "", &lv_font_montserrat_16, colMuted());
    _alarm_label = text(hc, "", &lv_font_montserrat_18, colWarn());

    // Info + Wi-Fi sharing
    lv_obj_t *ic = card(col);
    text(ic, "LINK & WI-FI", &lv_font_montserrat_14, colMuted());
    _info_label = text(ic, "", &lv_font_montserrat_16, colText());
    lv_label_set_long_mode(_info_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(_info_label, lv_pct(100));
    _share_btn = smallButton(ic, "Send Wi-Fi to helmet", shareCb);
    _radio_btn = smallButton(ic, "Turn Wi-Fi radio on", radioCb);

    _timer = lv_timer_create(timerCb, 100, this);
    updateUi();
}

void SafetyHelmet::updateUi()
{
    Snapshot s;
    if (!snapshot(s) || _bpm_value == nullptr) {
        return;
    }
    char buf[160];

    // Header
    if (s.link) {
        snprintf(buf, sizeof(buf), "Helmet connected  ch%u", s.channel);
    } else if (!s.radio_on) {
        snprintf(buf, sizeof(buf), "Wi-Fi radio is off");
    } else {
        snprintf(buf, sizeof(buf), "Searching for helmet...");
    }
    setText(_link_label, buf);
    lv_obj_set_style_text_color(_link_label, s.link ? colText() : colWarn(), 0);
    lv_obj_set_style_bg_color(_link_dot, s.link ? colOk() : colDanger(), 0);
    if (s.battery >= 0) {
        snprintf(buf, sizeof(buf), "%s%d%%", s.charging ? "+" : "", s.battery);
    } else {
        buf[0] = 0;
    }
    setText(_battery_label, buf);

    // Vitals
    const VitalsData &v = s.vitals;
    snprintf(buf, sizeof(buf), v.bpm ? "%u" : "--", v.bpm);
    setText(_bpm_value, buf);
    lv_obj_set_style_text_color(_bpm_value, v.valid ? colText() : colMuted(), 0);
    snprintf(buf, sizeof(buf), v.spo2 ? "%u" : "--", v.spo2);
    setText(_spo2_value, buf);
    const char *hint;
    lv_color_t hint_col = colMuted();
    if (!v.sensor_ok)      { hint = "Pulse sensor not found"; hint_col = colDanger(); }
    else if (!v.contact)   { hint = "Sensor not touching the skin"; hint_col = colWarn(); }
    else if (v.measuring)  { hint = "Measuring..."; }
    else if (!v.still)     { hint = "Hand moving - keep still"; hint_col = colWarn(); }
    else if (v.valid)      { hint = "Reading valid"; hint_col = colOk(); }
    else                   { hint = "Measuring..."; }
    setText(_hint, hint);
    lv_obj_set_style_text_color(_hint, hint_col, 0);

    // SOS
    const uint32_t now = lv_tick_get();
    if (s.sos == SosState::Sending) {
        setText(_sos_label, s.link ? "SENDING SOS..." : "SOS: finding helmet...");
        lv_obj_set_style_bg_color(_sos_btn, (now / 300) % 2 ? colDanger() : lv_color_hex(0x6E0000), 0);
        lv_obj_add_flag(_sos_bar, LV_OBJ_FLAG_HIDDEN);
    } else if (s.sos == SosState::Sent) {
        lv_obj_set_style_bg_color(_sos_btn, lv_color_hex(0x6E0000), 0);
        if (s.sos_cancel_pending) {
            setText(_sos_label, "CANCELLING SOS...");
            lv_obj_add_flag(_sos_bar, LV_OBJ_FLAG_HIDDEN);
        } else if (_sos_hold_start) {                 // holding: cancel the SOS
            const uint32_t held = now - _sos_hold_start;
            lv_obj_remove_flag(_sos_bar, LV_OBJ_FLAG_HIDDEN);
            lv_bar_set_value(_sos_bar, held > SSH_SOS_HOLD_MS ? SSH_SOS_HOLD_MS : held, LV_ANIM_OFF);
            setText(_sos_label, "KEEP HOLDING...");
            if (held >= SSH_SOS_HOLD_MS) {
                _sos_hold_start = 0;
                requestSosCancel();
            }
        } else {
            setText(_sos_label, "CANCEL SOS (hold 3 s)");
            lv_obj_add_flag(_sos_bar, LV_OBJ_FLAG_HIDDEN);
        }
    } else if (_sos_hold_start) {
        const uint32_t held = now - _sos_hold_start;
        lv_obj_remove_flag(_sos_bar, LV_OBJ_FLAG_HIDDEN);
        lv_bar_set_value(_sos_bar, held > SSH_SOS_HOLD_MS ? SSH_SOS_HOLD_MS : held, LV_ANIM_OFF);
        setText(_sos_label, "KEEP HOLDING...");
        if (held >= SSH_SOS_HOLD_MS) {
            _sos_hold_start = 0;
            requestSos();
        }
    } else {
        setText(_sos_label, "SOS  (hold 3 s)");
        lv_obj_set_style_bg_color(_sos_btn, colDanger(), 0);
        lv_obj_add_flag(_sos_bar, LV_OBJ_FLAG_HIDDEN);
    }

    // Helmet status
    if (s.link && s.have_status) {
        const StatusPkt &st = s.status;
        if (st.temp_x10 != INT16_MIN && st.hum != 255) {
            snprintf(buf, sizeof(buf), "Temp %.1f C   Humidity %u%%", st.temp_x10 / 10.0f, st.hum);
        } else {
            snprintf(buf, sizeof(buf), "Temp --   Humidity --");
        }
        setText(_env_label, buf);
        const char *gas = "Gas: warming up";
        lv_color_t gas_col = colMuted();
        switch (st.gas_level) {
        case GAS_NORMAL:        gas = "Gas: NORMAL";  gas_col = colOk(); break;
        case GAS_LEVEL_WARNING: gas = "Gas: WARNING"; gas_col = colWarn(); break;
        case GAS_LEVEL_DANGER:  gas = "Gas: DANGER";  gas_col = colDanger(); break;
        default: break;
        }
        setText(_gas_label, gas);
        lv_obj_set_style_text_color(_gas_label, gas_col, 0);
        char bat[16] = "--";
        if (st.bat_helmet != 255) {
            snprintf(bat, sizeof(bat), "%u%%", st.bat_helmet);
        }
        snprintf(buf, sizeof(buf), "Battery %s   GPS %s   Server %s%s", bat, st.gps_fix ? "OK" : "--",
                 (st.flags & STATUS_FLAG_MQTT) ? "OK" : "--",
                 (st.flags & STATUS_FLAG_SETUP) ? "\nHelmet needs Wi-Fi" : "");
        setText(_helmet_label, buf);
    } else {
        setText(_env_label, s.link ? "Waiting for helmet data..." : (s.paired ? "Helmet not connected" : "Helmet not paired"));
        setText(_gas_label, "Gas: --");
        lv_obj_set_style_text_color(_gas_label, colMuted(), 0);
        setText(_helmet_label, "");
    }
    int active = 0;
    for (int c = 1; c < ALARM_COUNT; c++) {
        active += s.alarm_state[c] == ALARM_STATE_ACTIVE;
    }
    if (active) {
        snprintf(buf, sizeof(buf), "! %d active alarm%s", active, active > 1 ? "s" : "");
    } else {
        buf[0] = 0;
    }
    setText(_alarm_label, buf);

    // Link & Wi-Fi info
    const uint8_t *m = s.watch_mac;
    const uint8_t *hm = s.helmet_mac;
    char helmet_text[40];
    if (s.paired) {
        snprintf(helmet_text, sizeof(helmet_text), "%02X:%02X:%02X:%02X:%02X:%02X", hm[0], hm[1], hm[2], hm[3], hm[4],
                 hm[5]);
    } else {
        snprintf(helmet_text, sizeof(helmet_text), "not paired");
    }
    snprintf(buf, sizeof(buf),
             "Watch %02X:%02X:%02X:%02X:%02X:%02X\nHelmet %s\nWi-Fi: %s%s",
             m[0], m[1], m[2], m[3], m[4], m[5], helmet_text,
             !s.radio_on ? "radio off" : (s.wifi_connected ? s.wifi_ssid : "not connected"),
             s.sharing_wifi ? "\nSending Wi-Fi to helmet..." : "");
    setText(_info_label, buf);
    if (s.wifi_connected && !s.sharing_wifi) {
        lv_obj_remove_flag(_share_btn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(_share_btn, LV_OBJ_FLAG_HIDDEN);
    }
    if (!s.radio_on) {
        lv_obj_remove_flag(_radio_btn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(_radio_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

void SafetyHelmet::releaseUi()
{
    if (_timer) {
        lv_timer_delete(_timer);
        _timer = nullptr;
    }
    // The Brookesia app screen owns and deletes the LVGL objects
    _link_dot = _link_label = _battery_label = nullptr;
    _bpm_value = _spo2_value = _hint = nullptr;
    _sos_btn = _sos_label = _sos_bar = nullptr;
    _env_label = _gas_label = _helmet_label = _alarm_label = nullptr;
    _info_label = _share_btn = _radio_btn = nullptr;
    _sos_hold_start = 0;
}

// --------------------------------------------------------------- Events -----
void SafetyHelmet::timerCb(lv_timer_t *t)
{
    auto *app = static_cast<SafetyHelmet *>(lv_timer_get_user_data(t));
    if (app) {
        app->updateUi();
    }
}

void SafetyHelmet::sosEventCb(lv_event_t *e)
{
    auto *app = static_cast<SafetyHelmet *>(lv_event_get_user_data(e));
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        Snapshot s;
        if (snapshot(s) && (s.sos == SosState::Idle || (s.sos == SosState::Sent && !s.sos_cancel_pending))) {
            app->_sos_hold_start = lv_tick_get();
            if (app->_sos_hold_start == 0) {
                app->_sos_hold_start = 1;
            }
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        app->_sos_hold_start = 0;
    }
}

void SafetyHelmet::shareCb(lv_event_t *) { shareWifiWithHelmet(); }
void SafetyHelmet::radioCb(lv_event_t *) { turnRadioOn(); }

// ------------------------------------------------------------ Lifecycle -----
bool SafetyHelmet::run()
{
    createUi();
    return true;
}

bool SafetyHelmet::back()
{
    return notifyCoreClosed();
}

bool SafetyHelmet::close()
{
    releaseUi();
    return true;
}

bool SafetyHelmet::pause()
{
    if (_timer) {
        lv_timer_pause(_timer);
    }
    _sos_hold_start = 0;
    return true;
}

bool SafetyHelmet::resume()
{
    if (_timer) {
        lv_timer_resume(_timer);
    }
    return true;
}

} // namespace esp_brookesia::apps
