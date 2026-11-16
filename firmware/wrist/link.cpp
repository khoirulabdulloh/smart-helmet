#include "link.h"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_mac.h>
#include "config.h"
#include "wrist_state.h"

struct RxItem {
  uint8_t mac[6];
  uint8_t len;
  uint8_t data[64];
};

static QueueHandle_t s_rxQueue = nullptr;
static AlertCallback s_onAlert = nullptr;
static bool     s_ready = false;
static uint16_t s_txSeq = 0;

static uint8_t  s_scanChannel = 1;
static uint32_t s_nextScanStep = 0;
static uint32_t s_nextHeartbeat = 0;
static uint32_t s_nextVitals = 0;

static uint16_t s_sosSeq = 0;
static uint32_t s_nextSosTx = 0;
static uint16_t s_cancelSeq = 0;
static uint32_t s_nextCancelTx = 0;
static uint32_t s_cancelDeadline = 0;

static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len <= 0 || len > (int)sizeof(RxItem::data)) return;
  RxItem it;
  memcpy(it.mac, info->src_addr, 6);
  it.len = (uint8_t)len;
  memcpy(it.data, data, len);
  xQueueSend(s_rxQueue, &it, 0);
}

static void fillHeader(PktHeader &h, PacketType type, uint16_t seq = 0) {
  h.magic = SSH_PROTO_MAGIC;
  h.version = SSH_PROTO_VERSION;
  h.type = type;
  h.seq = seq ? seq : ++s_txSeq;
}

static void sendToHelmet(const void *p, size_t len) {
  if (s_ready) esp_now_send(HELMET_MAC, (const uint8_t *)p, len);
}

static void sendHeartbeat() {
  HeartbeatPkt p;
  fillHeader(p.h, PKT_HEARTBEAT);
  p.battery = g_wrist.battery;
  sendToHelmet(&p, sizeof(p));
}

static void sendVitals() {
  VitalsPkt p;
  fillHeader(p.h, PKT_VITALS);
  p.bpm = g_wrist.bpm;
  p.spo2 = g_wrist.spo2;
  p.flags = (g_wrist.valid ? VITAL_FLAG_VALID : 0) |
            (g_wrist.still ? VITAL_FLAG_STILL : 0) |
            (g_wrist.contact ? VITAL_FLAG_CONTACT : 0);
  p.battery = g_wrist.battery;
  sendToHelmet(&p, sizeof(p));
}

static void setChannel(uint8_t ch) {
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
}

static bool macIsZero(const uint8_t *m) {
  for (int i = 0; i < 6; i++) if (m[i]) return false;
  return true;
}

bool linkBegin(AlertCallback onAlert) {
  s_onAlert = onAlert;
  s_rxQueue = xQueueCreate(16, sizeof(RxItem));

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);   // baca dari eFuse: selalu valid walau WiFi belum siap
  Serial.printf("[ESPNOW] MAC pergelangan (masukkan ke WRIST_MAC di firmware helm): "
                "%02X:%02X:%02X:%02X:%02X:%02X\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

  if (macIsZero(HELMET_MAC)) {
    Serial.println("[ESPNOW] HELMET_MAC belum diisi di config.h - link ke helm nonaktif");
    return false;
  }
  if (esp_now_init() != ESP_OK) {
    Serial.println("[ESPNOW] esp_now_init gagal");
    return false;
  }
  esp_now_set_pmk((const uint8_t *)ESPNOW_PMK);
  esp_now_register_recv_cb(onRecv);

  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, HELMET_MAC, 6);
  peer.channel = 0;            // ikut channel radio saat ini (diubah saat scan)
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = true;
  memcpy(peer.lmk, ESPNOW_LMK, ESP_NOW_KEY_LEN);
  if (esp_now_add_peer(&peer) != ESP_OK) {
    Serial.println("[ESPNOW] gagal menambah peer helm");
    return false;
  }
  s_ready = true;
  setChannel(s_scanChannel);
  return true;
}

static void handlePacket(const RxItem &it, uint32_t now) {
  if (memcmp(it.mac, HELMET_MAC, 6) != 0) return;
  if (it.len < sizeof(PktHeader)) return;
  const PktHeader *h = (const PktHeader *)it.data;
  if (h->magic != SSH_PROTO_MAGIC || h->version != SSH_PROTO_VERSION) return;

  g_wrist.lastRxMs = now;
  if (!g_wrist.linked) {
    g_wrist.linked = true;
    g_wrist.channel = s_scanChannel;
    Serial.printf("[ESPNOW] Terhubung ke helm di channel %d\n", s_scanChannel);
  }

  switch (h->type) {
    case PKT_ACK:
      if (it.len >= sizeof(AckPkt)) {
        const AckPkt *a = (const AckPkt *)it.data;
        if (a->acked_type == PKT_SOS && a->acked_seq == s_sosSeq && g_wrist.sos == SOS_SENDING) {
          g_wrist.sos = SOS_SENT;
          Serial.println("[ESPNOW] SOS diterima helm");
        }
        if (a->acked_type == PKT_FALL_CANCEL && a->acked_seq == s_cancelSeq) {
          g_wrist.fallCancelPending = false;
        }
      }
      break;

    case PKT_STATUS:
      if (it.len >= sizeof(StatusPkt)) {
        g_wrist.status = *(const StatusPkt *)it.data;
        g_wrist.haveStatus = true;
        // Sinkronisasi: jika helm tidak punya alarm aktif, hapus sisa alarm lama
        // (mis. ALERT "cleared" terlewat saat link sempat putus)
        if (g_wrist.status.active_alarms == 0 && !(g_wrist.status.flags & STATUS_FLAG_FALL_PENDING)) {
          for (int c = 0; c < ALARM_COUNT; c++) g_wrist.alarmState[c] = ALARM_STATE_CLEARED;
        }
      }
      break;

    case PKT_ALERT:
      if (it.len >= sizeof(AlertPkt)) {
        const AlertPkt *a = (const AlertPkt *)it.data;
        if (a->code < ALARM_COUNT) {
          g_wrist.alarmState[a->code] = (AlarmState)a->state;
          g_wrist.alarmValueX10[a->code] = a->value_x10;
          if (a->code == ALARM_FALL_DETECTED) g_wrist.fallCountdown = a->countdown;
          if (a->code == ALARM_SOS && a->state == ALARM_STATE_CLEARED) g_wrist.sos = SOS_IDLE;
          if (s_onAlert) s_onAlert(*a);
        }
      }
      break;
  }
}

void linkUpdate(uint32_t now) {
  if (!s_ready) return;

  RxItem it;
  while (xQueueReceive(s_rxQueue, &it, 0) == pdTRUE) handlePacket(it, now);

  // Putus jika lama tidak ada paket dari helm
  if (g_wrist.linked && now - g_wrist.lastRxMs > LINK_TIMEOUT_MS) {
    g_wrist.linked = false;
    g_wrist.haveStatus = false;
    Serial.println("[ESPNOW] Helm terputus, mencari ulang channel...");
  }

  if (!g_wrist.linked) {
    // Pindah channel 1..13 dan kirim heartbeat; helm membalas ACK di channel-nya
    if (now >= s_nextScanStep) {
      s_nextScanStep = now + SCAN_DWELL_MS;
      s_scanChannel = s_scanChannel >= SCAN_MAX_CHANNEL ? 1 : s_scanChannel + 1;
      setChannel(s_scanChannel);
      sendHeartbeat();
    }
  } else {
    if (now >= s_nextHeartbeat) { s_nextHeartbeat = now + HEARTBEAT_INTERVAL_MS; sendHeartbeat(); }
    if (now >= s_nextVitals)    { s_nextVitals = now + VITALS_INTERVAL_MS;       sendVitals(); }
  }

  // SOS diulang sampai ACK (juga saat sedang mencari helm)
  if (g_wrist.sos == SOS_SENDING && now >= s_nextSosTx) {
    s_nextSosTx = now + SOS_RETRY_MS;
    SosPkt p;
    fillHeader(p.h, PKT_SOS, s_sosSeq);
    sendToHelmet(&p, sizeof(p));
  }

  // "Saya OK" diulang sampai ACK, maksimal 5 detik
  if (g_wrist.fallCancelPending) {
    if (now > s_cancelDeadline) {
      g_wrist.fallCancelPending = false;
    } else if (now >= s_nextCancelTx) {
      s_nextCancelTx = now + 300;
      FallCancelPkt p;
      fillHeader(p.h, PKT_FALL_CANCEL, s_cancelSeq);
      sendToHelmet(&p, sizeof(p));
    }
  }
}

void linkSendSos() {
  s_sosSeq = ++s_txSeq;
  s_nextSosTx = 0;
  g_wrist.sos = SOS_SENDING;
  Serial.println("[ESPNOW] Mengirim SOS");
}

void linkSendFallCancel() {
  s_cancelSeq = ++s_txSeq;
  s_nextCancelTx = 0;
  s_cancelDeadline = millis() + 5000;
  g_wrist.fallCancelPending = true;
}
