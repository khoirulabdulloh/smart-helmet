#include "espnow_link.h"
#include "serial_log.h"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_mac.h>
#include <Preferences.h>
#include "config.h"
#include "protocol.h"
#include "wifi_manager.h"

struct RxItem {
  uint8_t mac[6];
  uint8_t len;
  uint8_t data[sizeof(WifiConfigPkt) + 8];   // largest packet we accept
};

static QueueHandle_t s_rxQueue = nullptr;
static bool     s_ready = false;
static uint16_t s_txSeq = 0;
static uint32_t s_nextStatus = 0;

// Alerts are sent once, and an ESP-NOW frame can be lost (Wi-Fi/MQTT traffic on the same radio), so the
// watch ACKs every alert and the helmet repeats it (same seq) until the ACK arrives. One slot per alarm
// code: a newer event for the same code replaces the older one (e.g. CLEARED replaces ACTIVE).
#define ALERT_RETRY_MS   400
#define ALERT_MAX_TRIES  50      // ~20 s
struct PendingAlert { bool used; AlertPkt pkt; uint8_t tries; uint32_t next; };
static PendingAlert s_pend[ALARM_COUNT];
static uint16_t s_lastSosSeq = 0xFFFF;
static uint16_t s_lastSosCancelSeq = 0xFFFF;
static uint16_t s_lastAlarmAckSeq = 0xFFFF;
static uint16_t s_lastCancelSeq = 0xFFFF;

// Runs in the Wi-Fi task: only copy into the queue, do not process here.
static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len <= 0 || len > (int)sizeof(RxItem::data)) return;
  RxItem item;
  memcpy(item.mac, info->src_addr, 6);
  item.len = (uint8_t)len;
  memcpy(item.data, data, len);
  xQueueSend(s_rxQueue, &item, 0);
}

static void fillHeader(PktHeader &h, PacketType type) {
  h.magic = SSH_PROTO_MAGIC;
  h.version = SSH_PROTO_VERSION;
  h.type = type;
  h.seq = ++s_txSeq;
}

// ---- Pairing: the watch's MAC and the per-pair key live in flash; unpaired by default
static Preferences s_pairPrefs;
static uint8_t     s_wristMac[6] = {};
static uint8_t     s_lmk[16] = {};
static bool        s_paired = false;

static bool macIsZero(const uint8_t *m) {
  for (int i = 0; i < 6; i++) if (m[i]) return false;
  return true;
}

static void loadPair() {
  s_pairPrefs.begin("pair", false);
  uint8_t mac[6], lmk[16];
  if (s_pairPrefs.getBytes("mac", mac, 6) == 6 && s_pairPrefs.getBytes("lmk", lmk, 16) == 16 && !macIsZero(mac)) {
    memcpy(s_wristMac, mac, 6);
    memcpy(s_lmk, lmk, 16);
    s_paired = true;
  }
}

static bool addWristPeer() {
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, s_wristMac, 6);
  peer.channel = 0;                 // 0 = follow the current Wi-Fi channel
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = true;
  memcpy(peer.lmk, s_lmk, ESP_NOW_KEY_LEN);
  return esp_now_add_peer(&peer) == ESP_OK || esp_now_is_peer_exist(s_wristMac);
}

bool espnowPaired() { return s_paired; }
void espnowOwnMac(uint8_t out[6]) { esp_read_mac(out, ESP_MAC_WIFI_STA); }
void espnowPeerMac(uint8_t out[6]) { memcpy(out, s_wristMac, 6); }

static void forgetLinkState() {
  for (int c = 0; c < ALARM_COUNT; c++) s_pend[c].used = false;
  StateLock lock;
  g_state.wristLastSeen = 0;
  g_state.wristLink = false;
}

bool espnowPair(const uint8_t mac[6], const uint8_t lmk[16]) {
  if (!s_ready || macIsZero(mac)) return false;
  if (s_paired) esp_now_del_peer(s_wristMac);
  memcpy(s_wristMac, mac, 6);
  memcpy(s_lmk, lmk, 16);
  if (!addWristPeer()) { s_paired = false; return false; }
  s_pairPrefs.putBytes("mac", s_wristMac, 6);
  s_pairPrefs.putBytes("lmk", s_lmk, 16);
  s_paired = true;
  forgetLinkState();
  return true;
}

void espnowUnpair() {
  if (s_paired && s_ready) esp_now_del_peer(s_wristMac);
  s_paired = false;
  memset(s_wristMac, 0, 6);
  memset(s_lmk, 0, 16);
  s_pairPrefs.remove("mac");
  s_pairPrefs.remove("lmk");
  forgetLinkState();
}

static bool sendToWrist(const void *pkt, size_t len) {
  if (!s_ready || !s_paired) return false;
  return esp_now_send(s_wristMac, (const uint8_t *)pkt, len) == ESP_OK;
}

static void sendAck(uint16_t seq, uint8_t type) {
  AckPkt a;
  fillHeader(a.h, PKT_ACK);
  a.acked_seq = seq;
  a.acked_type = type;
  sendToWrist(&a, sizeof(a));
}

bool espnowBegin() {
  s_rxQueue = xQueueCreate(16, sizeof(RxItem));
  uint8_t mac[6];
  espnowOwnMac(mac);                     // read from eFuse: valid even before Wi-Fi is up
  Serial.printf("[ESPNOW] Helmet MAC %02X:%02X:%02X:%02X:%02X:%02X\n",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

  if (esp_now_init() != ESP_OK) {
    Serial.println("[ESPNOW] esp_now_init failed");
    return false;
  }
  esp_now_set_pmk((const uint8_t *)ESPNOW_PMK);
  esp_now_register_recv_cb(onRecv);
  s_ready = true;

  loadPair();
  if (!s_paired) {
    Serial.println("[ESPNOW] Not paired with a watch: use `pair <watch MAC> <key>` (dashboard USB setup page)");
    return true;
  }
  if (!addWristPeer()) {
    Serial.println("[ESPNOW] failed to add the wrist peer");
    s_paired = false;
    return true;
  }
  Serial.printf("[ESPNOW] Ready. Paired watch: %02X:%02X:%02X:%02X:%02X:%02X\n",
                s_wristMac[0], s_wristMac[1], s_wristMac[2], s_wristMac[3], s_wristMac[4], s_wristMac[5]);
  return true;
}

static void handlePacket(const RxItem &it, uint32_t now) {
  if (!s_paired || memcmp(it.mac, s_wristMac, 6) != 0) return;   // not paired with this helmet
  if (it.len < sizeof(PktHeader)) return;
  const PktHeader *h = (const PktHeader *)it.data;
  if (h->magic != SSH_PROTO_MAGIC || h->version != SSH_PROTO_VERSION) return;

  wifiManagerHoldChannel(now);              // setup mode: the watch is on this channel, stay here

  // Wi-Fi details from the watch: handled outside the state lock (it may restart Wi-Fi)
  if (h->type == PKT_WIFI_CONFIG) {
    if (it.len >= sizeof(WifiConfigPkt) &&
        wifiManagerApplyFromWrist(*(const WifiConfigPkt *)it.data)) {
      sendAck(h->seq, h->type);
    }
    StateLock lock;
    g_state.wristLastSeen = now;
    return;
  }

  // Watch without Wi-Fi asks for ours: answer with the saved settings (encrypted peer only,
  // at most every 2 s). The watch asks the wearer before it uses them.
  if (h->type == PKT_WIFI_REQUEST) {
    static uint32_t lastReply = 0;
    NetConfig cfg;
    if (!wifiManagerInSetup() && wifiManagerGetConfig(cfg) && (lastReply == 0 || now - lastReply >= 2000)) {
      lastReply = now;
      WifiConfigPkt p = {};
      fillHeader(p.h, PKT_WIFI_CONFIG);
      memcpy(p.ssid, cfg.ssid, sizeof(p.ssid));
      memcpy(p.password, cfg.password, sizeof(p.password));
      memcpy(p.server, cfg.host, sizeof(p.server));
      p.mqtt_port = cfg.port;
      sendToWrist(&p, sizeof(p));
      memset(&p, 0, sizeof(p));
      LOG_PRINTLN("[ESPNOW] Watch asked for Wi-Fi: sent the saved network");
    }
    StateLock lock;
    g_state.wristLastSeen = now;
    return;
  }

  StateLock lock;
  g_state.wristLastSeen = now;

  switch (h->type) {
    case PKT_HEARTBEAT:
      if (it.len >= sizeof(HeartbeatPkt)) {
        g_state.wristBattery = ((const HeartbeatPkt *)it.data)->battery;
        sendAck(h->seq, h->type);   // the wrist uses heartbeat ACKs to find the channel
      }
      break;

    case PKT_VITALS:
      if (it.len >= sizeof(VitalsPkt)) {
        const VitalsPkt *v = (const VitalsPkt *)it.data;
        g_state.bpm = v->bpm;
        g_state.spo2 = v->spo2;
        g_state.vitalFlags = v->flags;
        g_state.wristBattery = v->battery;
        if (v->flags & VITAL_FLAG_VALID) g_state.vitalLastValid = now;
      }
      break;

    case PKT_ACK:
      if (it.len >= sizeof(AckPkt)) {
        const AckPkt *a = (const AckPkt *)it.data;
        if (a->acked_type == PKT_ALERT) {
          for (int c = 0; c < ALARM_COUNT; c++)
            if (s_pend[c].used && s_pend[c].pkt.h.seq == a->acked_seq) s_pend[c].used = false;
        }
      }
      break;

    case PKT_SOS:
      sendAck(h->seq, h->type);
      if (h->seq != s_lastSosSeq) {          // the wrist repeats SOS until it gets an ACK
        s_lastSosSeq = h->seq;
        g_state.sosRequest = true;
        LOG_PRINTLN("[ESPNOW] SOS received from the wrist");
      }
      break;

    case PKT_ALARM_ACK:
      if (it.len >= sizeof(AlarmAckPkt)) {
        const AlarmAckPkt *a = (const AlarmAckPkt *)it.data;
        sendAck(h->seq, h->type);
        if (h->seq != s_lastAlarmAckSeq && a->code > 0 && a->code < ALARM_COUNT) {
          s_lastAlarmAckSeq = h->seq;
          g_state.alarmAckMask |= (1u << a->code);
          LOG_PRINTF("[ESPNOW] Alarm %u acknowledged on the wrist\n", a->code);
        }
      }
      break;

    case PKT_SOS_CANCEL:
      sendAck(h->seq, h->type);
      if (h->seq != s_lastSosCancelSeq) {
        s_lastSosCancelSeq = h->seq;
        g_state.sosCancelRequest = true;
        LOG_PRINTLN("[ESPNOW] SOS cancel received from the wrist");
      }
      break;

    case PKT_FALL_CANCEL:
      sendAck(h->seq, h->type);
      if (h->seq != s_lastCancelSeq) {
        s_lastCancelSeq = h->seq;
        g_state.fallCancelRequest = true;
      }
      break;
  }
}

static void sendStatus() {
  StatusPkt p;
  fillHeader(p.h, PKT_STATUS);
  {
    StateLock lock;
    p.temp_x10 = isnan(g_state.tempC) ? INT16_MIN : (int16_t)lroundf(g_state.tempC * 10);
    p.hum = isnan(g_state.humidity) ? 255 : (uint8_t)lroundf(g_state.humidity);
    p.gas_level = g_state.gasLevel;
    p.gas_ratio_x1000 = isnan(g_state.gasRatio) ? 0 : (uint16_t)constrain(g_state.gasRatio * 1000, 0, 65535);
    p.gps_fix = g_state.gpsFix;
    p.sats = g_state.sats;
    p.bat_helmet = g_state.batteryPct;
    p.flags = (g_state.wifiConnected ? STATUS_FLAG_WIFI : 0) |
              (g_state.mqttConnected ? STATUS_FLAG_MQTT : 0) |
              (g_state.gasLevel == GAS_WARMUP ? STATUS_FLAG_GAS_WARMUP : 0) |
              (g_state.fallPending ? STATUS_FLAG_FALL_PENDING : 0) |
              (wifiManagerInSetup() ? STATUS_FLAG_SETUP : 0);
    p.active_alarms = g_state.activeAlarms;
  }
  sendToWrist(&p, sizeof(p));
}

// Setup mode: announce on the current channel that the helmet needs Wi-Fi details
void espnowSendSetupBeacon() {
  if (s_ready) sendStatus();
}

void espnowProcess(uint32_t now) {
  if (!s_rxQueue) return;
  RxItem it;
  while (xQueueReceive(s_rxQueue, &it, 0) == pdTRUE) handlePacket(it, now);

  bool link;
  {
    StateLock lock;
    link = g_state.wristLastSeen != 0 && (now - g_state.wristLastSeen) < WRIST_TIMEOUT_MS;
    if (link != g_state.wristLink) {
      g_state.wristLink = link;
      LOG_PRINTF("[ESPNOW] Wrist %s\n", link ? "CONNECTED" : "DISCONNECTED");
    }
  }

  for (int c = 0; c < ALARM_COUNT; c++) {          // repeat alerts the watch has not ACKed yet
    PendingAlert &pa = s_pend[c];
    if (!pa.used || now < pa.next) continue;
    if (pa.tries >= ALERT_MAX_TRIES) { pa.used = false; continue; }
    pa.tries++;
    pa.next = now + ALERT_RETRY_MS;
    sendToWrist(&pa.pkt, sizeof(pa.pkt));
  }

  if (link && now >= s_nextStatus) {
    s_nextStatus = now + WRIST_STATUS_INTERVAL_MS;
    sendStatus();
  }
}

void espnowSendAlert(const AlarmEvent &e) {
  AlertPkt p;
  fillHeader(p.h, PKT_ALERT);
  p.code = e.code;
  p.severity = e.severity;
  p.state = e.state;
  p.countdown = e.countdown;
  p.value_x10 = (int16_t)constrain(lroundf(e.value * 10), INT16_MIN, INT16_MAX);
  sendToWrist(&p, sizeof(p));
  if (e.code < ALARM_COUNT) {                       // repeat until the watch ACKs
    s_pend[e.code].used = true;
    s_pend[e.code].pkt = p;
    s_pend[e.code].tries = 1;
    s_pend[e.code].next = millis() + ALERT_RETRY_MS;
  }
}
