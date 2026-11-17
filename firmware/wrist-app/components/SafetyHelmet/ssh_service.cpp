#include "ssh_service.hpp"

#include <cstring>
#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "system_status.hpp"
#include "ssh_config.h"

namespace ssh {
namespace {

const char *TAG = "SSH:service";

struct RxItem {
    uint8_t mac[6];
    uint8_t len;
    uint8_t data[sizeof(WifiConfigPkt) + 8];
};

SemaphoreHandle_t s_mutex = nullptr;
QueueHandle_t     s_rx = nullptr;
Snapshot          s_snap;                   // shared with the UI, guarded by s_mutex
Vitals            s_vitals;

struct Lock {
    Lock() { xSemaphoreTake(s_mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_mutex); }
};

// ---- Service-task-only state
uint16_t s_seq = 0;
bool     s_espnow = false;
uint32_t s_last_rx = 0;
uint8_t  s_scan_ch = 1;
uint32_t s_next_scan = 0, s_next_hb = 0, s_next_vitals = 0, s_next_sys = 0, s_next_ps = 0;
uint16_t s_sos_seq = 0;
uint32_t s_next_sos = 0;
uint16_t s_alarm_ack_seq = 0;
uint8_t  s_alarm_ack_code = 0;
bool     s_alarm_ack_pending = false;
uint32_t s_next_alarm_ack = 0, s_alarm_ack_deadline = 0;
int      r_alarm_ack = -1;                  // request from the UI: alarm code, -1 = none
uint16_t s_sos_cancel_seq = 0;
uint32_t s_next_sos_cancel = 0, s_sos_cancel_deadline = 0;
uint16_t s_cancel_seq = 0;
uint32_t s_next_cancel = 0, s_cancel_deadline = 0;
WifiConfigPkt s_share_pkt = {};
uint16_t s_share_seq = 0;
uint32_t s_share_until = 0, s_next_share = 0;
WifiConfigPkt s_offer = {};                 // helmet's Wi-Fi offered to the watch
uint16_t s_offer_seq = 0;
uint32_t s_next_request = 0;
uint32_t s_declined_until = 0;
uint32_t s_wifi_down_since = 0;             // when the watch last lost (or never had) Wi-Fi
volatile bool s_wake_request = false;       // wrist raise detected (read by the screen manager)
volatile bool s_button_press = false;       // BOOT/PWR short press (read by the screen manager)
i2c_master_dev_handle_t s_tca = nullptr;    // TCA9554, read-only use (PWR button state)
int      s_pwr_idle = -1;                   // PWR pin level when not pressed (learned at start)
uint8_t  s_boot_cnt = 0, s_pwr_cnt = 0;     // consecutive "pressed" samples (debounce)
bool     s_boot_down = false, s_pwr_down = false;
uint32_t s_next_button = 0;
uint32_t s_face_away_at = 0, s_face_up_since = 0;
bool     s_imu_logged = false;
bool     s_has_saved_wifi = false;          // a network is stored in the Wi-Fi driver (Settings)

// ---- Requests from the UI (set under s_mutex, consumed by the service task)
bool r_sos = false, r_sos_cancel = false, r_cancel = false, r_share = false, r_radio = false;
bool r_answer = false, r_answer_yes = false;

uint32_t nowMs() { return (uint32_t)(esp_timer_get_time() / 1000); }
bool     due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

void copyStr(char *dst, size_t dst_len, const char *src, size_t src_max)
{
    size_t n = strnlen(src, src_max);
    if (n >= dst_len) {
        n = dst_len - 1;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

// ------------------------------------------------------------- ESP-NOW ------
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (len <= 0 || len > (int)sizeof(RxItem::data)) {
        return;
    }
    RxItem it;
    memcpy(it.mac, info->src_addr, 6);
    it.len = (uint8_t)len;
    memcpy(it.data, data, len);
    xQueueSend(s_rx, &it, 0);
}

void fillHeader(PktHeader &h, uint8_t type, uint16_t seq = 0)
{
    h.magic = SSH_PROTO_MAGIC;
    h.version = SSH_PROTO_VERSION;
    h.type = type;
    h.seq = seq ? seq : ++s_seq;
}

// ---- Pairing: the helmet's MAC and the per-pair key live in flash; unpaired by default
uint8_t s_helmet_mac[6] = {};
uint8_t s_lmk[16] = {};
volatile bool s_paired = false;

bool macIsZero(const uint8_t *m)
{
    for (int i = 0; i < 6; i++) {
        if (m[i]) {
            return false;
        }
    }
    return true;
}

void pairLoad()
{
    nvs_handle_t h;
    if (nvs_open("ssh_pair", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t mac[6], lmk[16];
    size_t nm = sizeof(mac), nl = sizeof(lmk);
    if (nvs_get_blob(h, "mac", mac, &nm) == ESP_OK && nm == 6 && nvs_get_blob(h, "lmk", lmk, &nl) == ESP_OK &&
            nl == 16 && !macIsZero(mac)) {
        memcpy(s_helmet_mac, mac, 6);
        memcpy(s_lmk, lmk, 16);
        s_paired = true;
    }
    nvs_close(h);
}

void pairSave(bool erase)
{
    nvs_handle_t h;
    if (nvs_open("ssh_pair", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    if (erase) {
        nvs_erase_key(h, "mac");
        nvs_erase_key(h, "lmk");
    } else {
        nvs_set_blob(h, "mac", s_helmet_mac, 6);
        nvs_set_blob(h, "lmk", s_lmk, 16);
    }
    nvs_commit(h);
    nvs_close(h);
}

bool addHelmetPeer()
{
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, s_helmet_mac, 6);
    peer.channel = 0;                       // follow the current radio channel
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = true;
    memcpy(peer.lmk, s_lmk, ESP_NOW_KEY_LEN);
    return esp_now_add_peer(&peer) == ESP_OK || esp_now_is_peer_exist(s_helmet_mac);
}

void sendToHelmet(const void *p, size_t n)
{
    if (s_espnow && s_paired) {
        esp_now_send(s_helmet_mac, (const uint8_t *)p, n);
    }
}

void sendAck(uint16_t seq, uint8_t type)
{
    AckPkt a;
    fillHeader(a.h, PKT_ACK);
    a.acked_seq = seq;
    a.acked_type = type;
    sendToHelmet(&a, sizeof(a));
}

bool espnowInit()
{
    if (s_espnow) {
        return true;
    }
    if (esp_now_init() != ESP_OK) {
        return false;
    }
    esp_now_set_pmk((const uint8_t *)SSH_ESPNOW_PMK);
    esp_now_register_recv_cb(onRecv);
    if (s_paired && !addHelmetPeer()) {
        esp_now_deinit();
        return false;
    }
    s_espnow = true;
    if (s_paired) {
        ESP_LOGI(TAG, "ESP-NOW ready, paired helmet %02X:%02X:%02X:%02X:%02X:%02X", s_helmet_mac[0],
                 s_helmet_mac[1], s_helmet_mac[2], s_helmet_mac[3], s_helmet_mac[4], s_helmet_mac[5]);
    } else {
        ESP_LOGI(TAG, "ESP-NOW ready, not paired with a helmet (use `pair <helmet MAC> <key>`)");
    }
    return true;
}

// Pair with a helmet (serial command): saved in flash, active at once
bool pairWithImpl(const uint8_t mac[6], const uint8_t lmk[16])
{
    if (macIsZero(mac)) {
        return false;
    }
    if (s_espnow && s_paired) {
        esp_now_del_peer(s_helmet_mac);
    }
    memcpy(s_helmet_mac, mac, 6);
    memcpy(s_lmk, lmk, 16);
    if (s_espnow && !addHelmetPeer()) {
        s_paired = false;
        return false;
    }
    s_paired = true;
    pairSave(false);
    Lock lock;
    s_snap.link = false;
    s_snap.have_status = false;
    return true;
}

void unpairImpl()
{
    if (s_espnow && s_paired) {
        esp_now_del_peer(s_helmet_mac);
    }
    s_paired = false;
    memset(s_helmet_mac, 0, 6);
    memset(s_lmk, 0, 16);
    pairSave(true);
    Lock lock;
    s_snap.link = false;
    s_snap.have_status = false;
}

uint8_t currentChannel()
{
    uint8_t primary = 0;
    wifi_second_chan_t second;
    if (esp_wifi_get_channel(&primary, &second) != ESP_OK) {
        return 0;
    }
    return primary;
}

// ------------------------------------------------------------- Packets ------
void handlePacket(const RxItem &it, uint32_t now)
{
    if (!s_paired || memcmp(it.mac, s_helmet_mac, 6) != 0 || it.len < sizeof(PktHeader)) {
        return;
    }
    const PktHeader *h = (const PktHeader *)it.data;
    if (h->magic != SSH_PROTO_MAGIC || h->version != SSH_PROTO_VERSION) {
        return;
    }
    s_last_rx = now;

    Lock lock;
    if (!s_snap.link) {
        s_snap.link = true;
        ESP_LOGI(TAG, "Helmet connected on channel %u", currentChannel());
    }
    s_snap.channel = currentChannel();

    switch (h->type) {
    case PKT_ACK:
        if (it.len >= sizeof(AckPkt)) {
            const AckPkt *a = (const AckPkt *)it.data;
            if (a->acked_type == PKT_SOS && a->acked_seq == s_sos_seq && s_snap.sos == SosState::Sending) {
                s_snap.sos = SosState::Sent;
                ESP_LOGI(TAG, "SOS confirmed by the helmet");
            } else if (a->acked_type == PKT_ALARM_ACK && a->acked_seq == s_alarm_ack_seq) {
                s_alarm_ack_pending = false;
            } else if (a->acked_type == PKT_SOS_CANCEL && a->acked_seq == s_sos_cancel_seq && s_snap.sos_cancel_pending) {
                s_snap.sos_cancel_pending = false;
                s_snap.sos = SosState::Idle;
                ESP_LOGI(TAG, "SOS cancelled (confirmed by the helmet)");
            } else if (a->acked_type == PKT_FALL_CANCEL && a->acked_seq == s_cancel_seq) {
                s_snap.fall_cancel_pending = false;
            } else if (a->acked_type == PKT_WIFI_CONFIG && a->acked_seq == s_share_seq && s_snap.sharing_wifi) {
                s_snap.sharing_wifi = false;
                s_snap.share_result_seq++;
                ESP_LOGI(TAG, "Helmet saved the shared Wi-Fi");
            }
        }
        break;

    case PKT_STATUS:
        if (it.len >= sizeof(StatusPkt)) {
            s_snap.status = *(const StatusPkt *)it.data;
            s_snap.have_status = true;
            const uint8_t flags = s_snap.status.flags;
            // Helmet has no active alarm: clear leftovers (a "cleared" ALERT may have been missed)
            if (s_snap.status.active_alarms == 0 && !(flags & STATUS_FLAG_FALL_PENDING)) {
                for (int c = 0; c < ALARM_COUNT; c++) {
                    if (s_snap.alarm_state[c] == ALARM_STATE_ACTIVE) {
                        s_snap.alarm_state[c] = ALARM_STATE_CLEARED;
                    }
                }
            }
            // Helmet asks for Wi-Fi and the watch has one: ask the wearer
            if ((flags & STATUS_FLAG_SETUP) && s_snap.wifi_connected && !s_snap.sharing_wifi &&
                    s_snap.prompt == WifiPrompt::None && due(now, s_declined_until)) {
                s_snap.prompt = WifiPrompt::ShareToHelmet;
                copyStr(s_snap.prompt_ssid, sizeof(s_snap.prompt_ssid), s_snap.wifi_ssid, 33);
                s_snap.prompt_seq++;
                ESP_LOGI(TAG, "Helmet needs Wi-Fi: asking the wearer to share \"%s\"", s_snap.prompt_ssid);
            }
        }
        break;

    case PKT_ALERT:
        if (it.len >= sizeof(AlertPkt)) {
            const AlertPkt *a = (const AlertPkt *)it.data;
            sendAck(h->seq, PKT_ALERT);       // the helmet repeats the alert until it gets this
            // A repeated alert (same seq and state, a few seconds apart) must not re-open a closed card
            static uint16_t last_seq[ALARM_COUNT];
            static uint8_t  last_state[ALARM_COUNT];
            static uint32_t last_ms[ALARM_COUNT];
            const bool dup = a->code < ALARM_COUNT && last_ms[a->code] != 0 && last_seq[a->code] == h->seq &&
                             last_state[a->code] == a->state && (uint32_t)(nowMs() - last_ms[a->code]) < 25000;
            if (a->code < ALARM_COUNT && !dup) {
                last_seq[a->code] = h->seq;
                last_state[a->code] = a->state;
                last_ms[a->code] = nowMs();
                s_snap.alarm_state[a->code] = a->state;
                s_snap.alarm_value_x10[a->code] = a->value_x10;
                if (a->code == ALARM_FALL_DETECTED) {
                    s_snap.fall_countdown = a->countdown;
                    s_snap.fall_countdown_seq++;
                }
                if (a->code == ALARM_SOS && a->state == ALARM_STATE_CLEARED) {
                    s_snap.sos = SosState::Idle;
                }
                s_snap.last_alert_code = a->code;
                s_snap.last_alert_state = a->state;
                s_snap.alert_seq++;
            }
        }
        break;

    case PKT_WIFI_CONFIG:                       // helmet answers our PKT_WIFI_REQUEST
        if (it.len >= sizeof(WifiConfigPkt) && !s_snap.wifi_connected &&
                s_snap.prompt == WifiPrompt::None && due(now, s_declined_until)) {
            s_offer = *(const WifiConfigPkt *)it.data;
            s_offer_seq = h->seq;
            s_snap.prompt = WifiPrompt::UseHelmetWifi;
            copyStr(s_snap.prompt_ssid, sizeof(s_snap.prompt_ssid), s_offer.ssid, sizeof(s_offer.ssid));
            s_snap.prompt_seq++;
            ESP_LOGI(TAG, "Helmet offered its Wi-Fi \"%s\": asking the wearer", s_snap.prompt_ssid);
        }
        break;

    default:
        break;
    }
}

// ------------------------------------------------------------ Wi-Fi share ---
void startSharingWifi(uint32_t now)
{
    wifi_config_t cfg = {};
    if (esp_wifi_get_config(WIFI_IF_STA, &cfg) != ESP_OK || cfg.sta.ssid[0] == 0) {
        ESP_LOGW(TAG, "No Wi-Fi to share");
        return;
    }
    s_share_pkt = {};
    copyStr(s_share_pkt.ssid, sizeof(s_share_pkt.ssid), (const char *)cfg.sta.ssid, sizeof(cfg.sta.ssid));
    copyStr(s_share_pkt.password, sizeof(s_share_pkt.password), (const char *)cfg.sta.password,
            sizeof(cfg.sta.password));
    s_share_pkt.server[0] = 0;              // keep the helmet's server address
    s_share_pkt.mqtt_port = 0;
    s_share_seq = ++s_seq;
    fillHeader(s_share_pkt.h, PKT_WIFI_CONFIG, s_share_seq);
    s_share_until = now + SSH_WIFI_SHARE_WINDOW_MS;
    s_next_share = now;
    Lock lock;
    s_snap.sharing_wifi = true;
    ESP_LOGI(TAG, "Sharing Wi-Fi \"%s\" with the helmet", s_share_pkt.ssid);
}

void useHelmetWifi()
{
    wifi_config_t cfg = {};
    copyStr((char *)cfg.sta.ssid, sizeof(cfg.sta.ssid), s_offer.ssid, sizeof(s_offer.ssid));
    copyStr((char *)cfg.sta.password, sizeof(cfg.sta.password), s_offer.password, sizeof(s_offer.password));
    cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;    // accept any security the network uses
    const esp_err_t r = brookesia::system_status::connect_wifi(cfg);
    ESP_LOGI(TAG, "Joining the helmet's Wi-Fi \"%s\": %s", (const char *)cfg.sta.ssid, esp_err_to_name(r));
    if (r == ESP_OK) {
        sendAck(s_offer_seq, PKT_WIFI_CONFIG);
    }
    memset(&s_offer, 0, sizeof(s_offer));          // do not keep the password around
}

// ---------------------------------------------------------- System status ---
void refreshSystem()
{
    brookesia::system_status::Snapshot ss;
    const bool ok = brookesia::system_status::get_snapshot(ss);
    char ssid[33] = {};
    // Ask the driver directly: system_status' snapshot can lag a second behind a new connection
    wifi_ap_record_t ap;
    const bool associated = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    if (associated) {
        copyStr(ssid, sizeof(ssid), (const char *)ap.ssid, sizeof(ap.ssid));
    }
    wifi_config_t cfg = {};
    s_has_saved_wifi = esp_wifi_get_config(WIFI_IF_STA, &cfg) == ESP_OK && cfg.sta.ssid[0] != 0;
    memset(cfg.sta.password, 0, sizeof(cfg.sta.password));

    const uint32_t now = nowMs();
    Lock lock;
    if (ok) {
        s_snap.radio_on = ss.wifi_enabled;
    }
    const bool connected = associated || (ok && ss.wifi_connected);
    if (connected) {
        s_wifi_down_since = 0;
        // Joined a network while the "use the helmet's Wi-Fi" question was open: no longer needed
        if (s_snap.prompt == WifiPrompt::UseHelmetWifi) {
            s_snap.prompt = WifiPrompt::None;
            memset(&s_offer, 0, sizeof(s_offer));
            ESP_LOGI(TAG, "Watch is on Wi-Fi now: closing the helmet Wi-Fi question");
        }
    } else if (s_wifi_down_since == 0) {
        s_wifi_down_since = now ? now : 1;
    }
    s_snap.wifi_connected = connected;
    if (ok) {
        s_snap.battery = (ss.battery_valid && ss.battery_present) ? ss.battery_percent : -1;
        s_snap.charging = ss.charging;
    }
    memcpy(s_snap.wifi_ssid, ssid, sizeof(ssid));
    s_snap.espnow_ready = s_espnow;
    s_snap.paired = s_paired;
    memcpy(s_snap.helmet_mac, s_helmet_mac, 6);
}

// ------------------------------------------------------------ Wrist raise ---
// "Turn the wrist to look": the watch goes from face-away (arm hanging / turned) to
// face-up within SSH_WRIST_WINDOW_MS and stays face-up for SSH_WRIST_HOLD_MS.
void detectWristRaise(uint32_t now)
{
    float x, y, z;
    if (!s_vitals.accel(x, y, z)) {
        return;
    }
    if (!s_imu_logged && now > 9000) {           // once, to check SSH_FACE_UP_SIGN
        s_imu_logged = true;
        ESP_LOGI(TAG, "IMU at boot: x=%.2f y=%.2f z=%.2f g (face-up on a table: z should be %s)", x, y, z,
                 SSH_FACE_UP_SIGN > 0 ? "about +1" : "about -1");
    }
#if SSH_WRIST_WAKE_ENABLED
    const float up = SSH_FACE_UP_SIGN * z;
    if (up < SSH_FACE_AWAY_G) {
        s_face_away_at = now ? now : 1;
        s_face_up_since = 0;
        return;
    }
    if (up > SSH_FACE_UP_G) {
        if (s_face_up_since == 0) {
            s_face_up_since = now ? now : 1;
        }
        if (s_face_away_at != 0 && now - s_face_up_since >= SSH_WRIST_HOLD_MS &&
                s_face_up_since - s_face_away_at <= SSH_WRIST_WINDOW_MS) {
            s_face_away_at = 0;                     // one wake per gesture
            s_wake_request = true;
        }
    }
#endif
}

// ---------------------------------------------------------------- Buttons ---
int readPwrLevel()
{
    if (s_tca == nullptr) {
        return -1;
    }
    uint8_t reg = 0x00, in = 0;                 // TCA9554 input port register (read only)
    if (i2c_master_transmit_receive(s_tca, &reg, 1, &in, 1, 20) != ESP_OK) {
        return -1;
    }
    return (in >> SSH_PWR_EXIO_PIN) & 1;
}

void buttonsInit(i2c_master_bus_handle_t bus)
{
#if SSH_BOOT_BUTTON_ENABLED
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << SSH_BOOT_GPIO;
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&io);
#endif
#if SSH_PWR_BUTTON_ENABLED
    if (bus != nullptr && i2c_master_probe(bus, SSH_TCA9554_ADDR, 50) == ESP_OK) {
        i2c_device_config_t cfg = {};
        cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        cfg.device_address = SSH_TCA9554_ADDR;
        cfg.scl_speed_hz = 400000;
        if (i2c_master_bus_add_device(bus, &cfg, &s_tca) == ESP_OK) {
            s_pwr_idle = readPwrLevel();        // assume PWR is not pressed at boot
        }
    }
#endif
    ESP_LOGI(TAG, "Buttons: BOOT %s, PWR %s (idle level %d)", SSH_BOOT_BUTTON_ENABLED ? "on" : "off",
             s_tca ? "on" : "not available", s_pwr_idle);
}

// Debounced press detection (2 samples, 30 ms apart); one event per press, on press-down
void pollButtons(uint32_t now)
{
    if (!due(now, s_next_button)) {
        return;
    }
    s_next_button = now + 30;
#if SSH_BOOT_BUTTON_ENABLED
    const bool boot = gpio_get_level((gpio_num_t)SSH_BOOT_GPIO) == 0;
    s_boot_cnt = boot ? (uint8_t)(s_boot_cnt < 255 ? s_boot_cnt + 1 : 255) : 0;
    if (s_boot_cnt == 2 && !s_boot_down) {
        s_boot_down = true;
        s_button_press = true;
        ESP_LOGI(TAG, "BOOT button pressed");
    } else if (!boot) {
        s_boot_down = false;
    }
#endif
#if SSH_PWR_BUTTON_ENABLED
    if (s_tca != nullptr && s_pwr_idle >= 0) {
        const int level = readPwrLevel();
        const bool pwr = level >= 0 && level != s_pwr_idle;
        s_pwr_cnt = pwr ? (uint8_t)(s_pwr_cnt < 255 ? s_pwr_cnt + 1 : 255) : 0;
        if (s_pwr_cnt == 2 && !s_pwr_down) {
            s_pwr_down = true;
            s_button_press = true;
            ESP_LOGI(TAG, "PWR button pressed");
        } else if (!pwr) {
            s_pwr_down = false;
        }
    }
#endif
}

// ---------------------------------------------------------------- Task ------
void serviceTask(void *)
{
    vTaskDelay(pdMS_TO_TICKS(3000));        // let Waveshare's system_status start first

    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    ESP_LOGI(TAG, "Watch MAC %02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    {
        Lock lock;
        memcpy(s_snap.watch_mac, mac, 6);
    }

    refreshSystem();
    bool radio_on;
    {
        Lock lock;
        radio_on = s_snap.radio_on;
    }
    if (!radio_on) {
        // ESP-NOW needs the radio. Switch Wi-Fi on through Waveshare's own service (persisted);
        // with no saved network it simply stays idle.
        ESP_LOGI(TAG, "Wi-Fi is off: switching it on for the helmet link");
        brookesia::system_status::set_wifi_enabled(true);
    }

    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (bus != nullptr) {
        s_vitals.begin(bus);
    } else {
        ESP_LOGE(TAG, "Board I2C bus not available");
    }
    buttonsInit(bus);

    for (;;) {
        const uint32_t now = nowMs();
        s_vitals.update(now);
        detectWristRaise(now);
        pollButtons(now);

        if (due(now, s_next_sys)) {
            s_next_sys = now + 1000;
            refreshSystem();
            bool on;
            {
                Lock lock;
                on = s_snap.radio_on;
            }
            if (on) {
                espnowInit();
            }
        }
#if SSH_DISABLE_WIFI_POWER_SAVE
        if (s_espnow && due(now, s_next_ps)) {
            s_next_ps = now + 10000;
            esp_wifi_set_ps(WIFI_PS_NONE);
        }
#endif

        // ---- Requests from the UI
        bool do_sos, do_sos_cancel, do_cancel, do_share, do_radio, do_answer, answer_yes;
        WifiPrompt prompt;
        bool wifi_connected, link;
        {
            Lock lock;
            do_sos = r_sos;       r_sos = false;
            do_sos_cancel = r_sos_cancel; r_sos_cancel = false;
            do_cancel = r_cancel; r_cancel = false;
            do_share = r_share;   r_share = false;
            do_radio = r_radio;   r_radio = false;
            do_answer = r_answer; r_answer = false;
            answer_yes = r_answer_yes;
            prompt = s_snap.prompt;
            wifi_connected = s_snap.wifi_connected;
            link = s_snap.link;
            if (do_sos) {
                s_snap.sos = SosState::Sending;
            }
            if (do_sos_cancel && s_snap.sos == SosState::Sent) {
                s_snap.sos_cancel_pending = true;
            }
            if (do_cancel) {
                s_snap.fall_cancel_pending = true;
            }
            if (do_answer) {
                s_snap.prompt = WifiPrompt::None;
            }
        }
        if (do_radio) {
            brookesia::system_status::set_wifi_enabled(true);
        }
        if (do_sos) {
            s_sos_seq = ++s_seq;
            s_next_sos = now;
            ESP_LOGI(TAG, "SOS requested");
        }
        int ack_code = -1;
        {
            Lock lock;
            ack_code = r_alarm_ack;
            r_alarm_ack = -1;
        }
        if (ack_code > 0) {
            s_alarm_ack_code = (uint8_t)ack_code;
            s_alarm_ack_seq = ++s_seq;
            s_alarm_ack_pending = true;
            s_next_alarm_ack = now;
            s_alarm_ack_deadline = now + 5000;
            ESP_LOGI(TAG, "Alarm %d acknowledged on the watch", ack_code);
        }
        if (do_sos_cancel) {
            s_sos_cancel_seq = ++s_seq;
            s_next_sos_cancel = now;
            s_sos_cancel_deadline = now + 5000;
            ESP_LOGI(TAG, "SOS cancel requested");
        }
        if (do_cancel) {
            s_cancel_seq = ++s_seq;
            s_next_cancel = now;
            s_cancel_deadline = now + SSH_FALL_CANCEL_WINDOW_MS;
        }
        if (do_share && wifi_connected) {
            startSharingWifi(now);
        }
        if (do_answer) {
            ESP_LOGI(TAG, "Wearer answered the Wi-Fi question: %s", answer_yes ? "yes" : "not now");
            if (!answer_yes) {
                s_declined_until = now + 10 * 60 * 1000;
                memset(&s_offer, 0, sizeof(s_offer));
            } else if (prompt == WifiPrompt::ShareToHelmet) {
                startSharingWifi(now);
            } else if (prompt == WifiPrompt::UseHelmetWifi) {
                useHelmetWifi();
            }
        }

        // ---- Incoming packets
        RxItem it;
        while (xQueueReceive(s_rx, &it, 0) == pdTRUE) {
            handlePacket(it, now);
        }

        // ---- Link supervision
        if (link && now - s_last_rx > SSH_LINK_TIMEOUT_MS) {
            Lock lock;
            s_snap.link = false;
            s_snap.have_status = false;
            link = false;
            ESP_LOGI(TAG, "Helmet link lost");
        }

        if (s_espnow && s_paired) {          // unpaired: nothing to look for, stay quiet
            if (!link) {
                if (due(now, s_next_scan)) {
                    if (!wifi_connected) {
                        // Not on any Wi-Fi: hop channels 1-13 until the helmet answers
                        s_next_scan = now + SSH_SCAN_DWELL_MS;
                        s_scan_ch = s_scan_ch >= SSH_SCAN_MAX_CHANNEL ? 1 : s_scan_ch + 1;
                        esp_wifi_set_channel(s_scan_ch, WIFI_SECOND_CHAN_NONE);   // may fail while connecting
                    } else {
                        // On Wi-Fi: the channel is fixed by the router (helmet must use the same network)
                        s_next_scan = now + SSH_HEARTBEAT_MS;
                    }
                    HeartbeatPkt p;
                    fillHeader(p.h, PKT_HEARTBEAT);
                    p.battery = 255;
                    {
                        Lock lock;
                        if (s_snap.battery >= 0) {
                            p.battery = (uint8_t)s_snap.battery;
                        }
                    }
                    sendToHelmet(&p, sizeof(p));
                }
            } else {
                if (due(now, s_next_hb)) {
                    s_next_hb = now + SSH_HEARTBEAT_MS;
                    HeartbeatPkt p;
                    fillHeader(p.h, PKT_HEARTBEAT);
                    Lock lock;
                    p.battery = s_snap.battery >= 0 ? (uint8_t)s_snap.battery : 255;
                    sendToHelmet(&p, sizeof(p));
                }
                if (due(now, s_next_vitals)) {
                    s_next_vitals = now + SSH_VITALS_MS;
                    const VitalsData &v = s_vitals.data();
                    VitalsPkt p;
                    fillHeader(p.h, PKT_VITALS);
                    p.bpm = v.bpm;
                    p.spo2 = v.spo2;
                    p.flags = (v.valid ? VITAL_FLAG_VALID : 0) | (v.still ? VITAL_FLAG_STILL : 0) |
                              (v.contact ? VITAL_FLAG_CONTACT : 0);
                    Lock lock;
                    p.battery = s_snap.battery >= 0 ? (uint8_t)s_snap.battery : 255;
                    sendToHelmet(&p, sizeof(p));
                }
                // Watch without Wi-Fi: ask the helmet for its Wi-Fi now and then
                bool radio_ok;
                WifiPrompt pr;
                {
                    Lock lock;
                    radio_ok = s_snap.radio_on;
                    pr = s_snap.prompt;
                }
                // Only when the watch has no saved network, or the saved one has failed for 60 s
                // (otherwise Waveshare's service is still connecting it)
                const bool wifi_missing = !wifi_connected && s_wifi_down_since != 0 &&
                                          (!s_has_saved_wifi || now - s_wifi_down_since > 60000);
                if (wifi_missing && radio_ok && pr == WifiPrompt::None && due(now, s_declined_until) &&
                        due(now, s_next_request)) {
                    s_next_request = now + SSH_WIFI_REQUEST_EVERY_MS;
                    WifiRequestPkt p;
                    fillHeader(p.h, PKT_WIFI_REQUEST);
                    sendToHelmet(&p, sizeof(p));
                    ESP_LOGI(TAG, "No Wi-Fi on the watch: asking the helmet for its network");
                }
            }

            // SOS: repeat until the helmet confirms (also while searching for it)
            bool sending_sos, cancel_pending, sharing;
            {
                Lock lock;
                sending_sos = s_snap.sos == SosState::Sending;
                cancel_pending = s_snap.fall_cancel_pending;
                sharing = s_snap.sharing_wifi;
            }
            if (sending_sos && due(now, s_next_sos)) {
                s_next_sos = now + SSH_SOS_RETRY_MS;
                SosPkt p;
                fillHeader(p.h, PKT_SOS, s_sos_seq);
                sendToHelmet(&p, sizeof(p));
            }
            bool sos_cancel_pending;
            {
                Lock lock;
                sos_cancel_pending = s_snap.sos_cancel_pending;
            }
            if (s_alarm_ack_pending) {
                if (due(now, s_alarm_ack_deadline)) {
                    s_alarm_ack_pending = false;               // helmet did not answer
                } else if (due(now, s_next_alarm_ack)) {
                    s_next_alarm_ack = now + 300;
                    AlarmAckPkt p;
                    fillHeader(p.h, PKT_ALARM_ACK, s_alarm_ack_seq);
                    p.code = s_alarm_ack_code;
                    sendToHelmet(&p, sizeof(p));
                }
            }
            if (sos_cancel_pending) {
                if (due(now, s_sos_cancel_deadline)) {
                    Lock lock;
                    s_snap.sos_cancel_pending = false;      // helmet did not answer: SOS stays active
                    ESP_LOGW(TAG, "Helmet did not confirm the SOS cancel");
                } else if (due(now, s_next_sos_cancel)) {
                    s_next_sos_cancel = now + 300;
                    SosPkt p;
                    fillHeader(p.h, PKT_SOS_CANCEL, s_sos_cancel_seq);
                    sendToHelmet(&p, sizeof(p));
                }
            }
            if (cancel_pending) {
                if (due(now, s_cancel_deadline)) {
                    Lock lock;
                    s_snap.fall_cancel_pending = false;
                } else if (due(now, s_next_cancel)) {
                    s_next_cancel = now + 300;
                    FallCancelPkt p;
                    fillHeader(p.h, PKT_FALL_CANCEL, s_cancel_seq);
                    sendToHelmet(&p, sizeof(p));
                }
            }
            if (sharing) {
                if (due(now, s_share_until)) {
                    Lock lock;
                    s_snap.sharing_wifi = false;
                    memset(&s_share_pkt, 0, sizeof(s_share_pkt));
                    ESP_LOGW(TAG, "Helmet did not confirm the shared Wi-Fi");
                } else if (due(now, s_next_share)) {
                    s_next_share = now + SSH_WIFI_SHARE_RETRY_MS;
                    sendToHelmet(&s_share_pkt, sizeof(s_share_pkt));
                }
            }
        }

        // ---- Publish vitals for the UI
        {
            Lock lock;
            s_snap.vitals = s_vitals.data();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

} // namespace

// ----------------------------------------------------------------- Public ---
esp_err_t start()
{
    if (s_mutex != nullptr) {
        return ESP_OK;
    }
    pairLoad();                         // the paired helmet (none by default) comes from flash
    s_mutex = xSemaphoreCreateMutex();
    s_rx = xQueueCreate(16, sizeof(RxItem));
    if (s_mutex == nullptr || s_rx == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    // Stack in internal RAM; the Maxim algorithm and buffers are static, so 8 KB is enough
    if (xTaskCreate(serviceTask, "ssh_service", 8192, nullptr, 5, nullptr) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    consoleStart();
    return ESP_OK;
}

bool snapshot(Snapshot &out)
{
    if (s_mutex == nullptr) {
        return false;
    }
    Lock lock;
    out = s_snap;
    return true;
}

void requestSos()          { if (s_mutex) { Lock l; r_sos = true; } }
void requestWake()         { s_wake_request = true; }
bool pairWith(const uint8_t mac[6], const uint8_t lmk[16]) { return s_mutex ? pairWithImpl(mac, lmk) : false; }
void unpair()              { if (s_mutex) { unpairImpl(); } }
void requestAlarmAck(uint8_t code) { if (s_mutex) { Lock l; r_alarm_ack = code; } }
void requestSosCancel()    { if (s_mutex) { Lock l; r_sos_cancel = true; } }
void sendFallCancel()      { if (s_mutex) { Lock l; r_cancel = true; } }
void shareWifiWithHelmet() { if (s_mutex) { Lock l; r_share = true; } }
void turnRadioOn()         { if (s_mutex) { Lock l; r_radio = true; } }
bool consumeButtonPress()
{
    if (!s_button_press) {
        return false;
    }
    s_button_press = false;
    return true;
}

bool consumeWakeRequest()
{
    if (!s_wake_request) {
        return false;
    }
    s_wake_request = false;
    return true;
}
void answerPrompt(bool yes)
{
    if (s_mutex) {
        Lock l;
        r_answer = true;
        r_answer_yes = yes;
    }
}

} // namespace ssh
