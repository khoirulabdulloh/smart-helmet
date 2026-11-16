#include "ui.h"
#include <Arduino_GFX_Library.h>
#include "src/fonts/FreeSans9pt7b.h"
#include "src/fonts/FreeSansBold12pt7b.h"
#include "src/fonts/FreeSansBold18pt7b.h"
#include "src/fonts/FreeSansBold24pt7b.h"
#include "config.h"
#include "board.h"
#include "link.h"
#include "wrist_state.h"

// ---------------------------------------------------------------- Warna -----
#define C565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))
static const uint16_t COL_BG      = C565(0, 0, 0);
static const uint16_t COL_CARD    = C565(28, 30, 36);
static const uint16_t COL_TEXT    = C565(240, 240, 240);
static const uint16_t COL_MUTED   = C565(150, 155, 165);
static const uint16_t COL_OK      = C565(40, 200, 90);
static const uint16_t COL_WARN    = C565(255, 170, 0);
static const uint16_t COL_DANGER  = C565(230, 40, 40);
static const uint16_t COL_DARKRED = C565(110, 0, 0);
static const uint16_t COL_INFO    = C565(60, 140, 255);
static const uint16_t COL_HEART   = C565(255, 70, 90);

// ------------------------------------------------------------ Teks alarm ----
struct AlarmText { const char *title; const char *advice; };
static const AlarmText ALARM_TEXT[ALARM_COUNT] = {
  {"", ""},
  {"JATUH\nTERDETEKSI",         "Control Room telah diberitahu"},
  {"BENTURAN\nKERAS",           "Periksa kondisi Anda"},
  {"SOS\nAKTIF",                "Bantuan sedang diberitahu"},
  {"GAS\nWASPADA",              "Jauhi sumber gas/asap"},
  {"GAS\nBAHAYA!",              "SEGERA tinggalkan area!"},
  {"SUHU\nPANAS",               "Istirahat & minum air"},
  {"DETAK JANTUNG\nABNORMAL",   "Hentikan aktivitas, duduk"},
  {"OKSIGEN DARAH\nRENDAH",     "Hentikan aktivitas, cari udara segar"},
  {"JAM\nTERPUTUS",             "Dekatkan jam ke helm"},
  {"BATERAI HELM\nLEMAH",       "Segera isi daya helm"},
  {"BATERAI HELM\nKRITIS",      "Isi daya helm sekarang"},
  {"BATERAI JAM\nLEMAH",        "Segera isi daya jam"},
  {"BATERAI JAM\nKRITIS",       "Isi daya jam sekarang"},
};

static Severity severityOf(AlarmCode c) {
  switch (c) {
    case ALARM_FALL_DETECTED: case ALARM_SOS: case ALARM_GAS_DANGER: case ALARM_SPO2_LOW:
      return SEV_CRITICAL;
    case ALARM_IMPACT: case ALARM_GAS_WARNING: case ALARM_HEAT_STRESS: case ALARM_HR_ABNORMAL:
      return SEV_HIGH;
    case ALARM_WRIST_DISCONNECTED: case ALARM_BATTERY_CRITICAL: case ALARM_WRIST_BATTERY_CRITICAL:
      return SEV_MEDIUM;
    default:
      return SEV_LOW;
  }
}

static uint16_t severityColor(Severity s) {
  switch (s) {
    case SEV_CRITICAL: return COL_DANGER;
    case SEV_HIGH:     return COL_WARN;
    case SEV_MEDIUM:   return C565(220, 200, 0);
    default:           return COL_INFO;
  }
}

// ------------------------------------------------------------ State UI ------
enum Screen : uint8_t { SCR_MAIN, SCR_ALERT, SCR_FALL };

static Arduino_GFX *g = nullptr;
static Screen    s_screen = SCR_MAIN;
static AlarmCode s_alertCode = ALARM_NONE;
static uint32_t  s_nextDraw = 0;
static bool      s_dirty = true;

static uint32_t  s_lastTouchMs = 0;
static uint8_t   s_brightness = 0;
static bool      s_wasPressed = false;
static int16_t   s_pressX = 0, s_pressY = 0;
static uint32_t  s_sosHoldStart = 0;     // 0 = tidak sedang menahan tombol SOS
static bool      s_sosTriggered = false;

struct Rect {
  int16_t x, y, w, h;
  bool contains(int16_t px, int16_t py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};
static const Rect BTN_SOS       = {20, 368, 328, 68};
static const Rect BTN_FALL_OK   = {34, 300, 300, 110};
static const Rect BTN_ALERT_OK  = {84, 360, 200, 64};

// --------------------------------------------------------- Helper gambar ----
static void textAt(const char *s, int16_t x, int16_t y, const GFXfont *f, uint16_t col, uint8_t size = 1) {
  g->setFont(f);
  g->setTextSize(size);
  g->setTextColor(col);
  g->setCursor(x, y);
  g->print(s);
}

static int16_t textWidth(const char *s, const GFXfont *f, uint8_t size = 1) {
  int16_t x1, y1;
  uint16_t w, h;
  g->setFont(f);
  g->setTextSize(size);
  g->getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  return w;
}

// Teks rata tengah; mendukung beberapa baris dipisah '\n'. y = baseline baris pertama.
static void textCentered(const char *s, int16_t cx, int16_t y, const GFXfont *f, uint16_t col,
                         uint8_t size = 1, int16_t lineH = 0) {
  char buf[64];
  const char *p = s;
  while (*p) {
    const char *nl = strchr(p, '\n');
    size_t n = nl ? (size_t)(nl - p) : strlen(p);
    n = min(n, sizeof(buf) - 1);
    memcpy(buf, p, n);
    buf[n] = 0;
    textAt(buf, cx - textWidth(buf, f, size) / 2, y, f, col, size);
    y += lineH ? lineH : (int16_t)(f->yAdvance * size);
    p = nl ? nl + 1 : p + n;
  }
}

static void button(const Rect &r, uint16_t fill, const char *label, const GFXfont *f, uint16_t textCol) {
  g->fillRoundRect(r.x, r.y, r.w, r.h, 18, fill);
  int16_t baseline = r.y + r.h / 2 + (f->yAdvance / 3);
  textCentered(label, r.x + r.w / 2, baseline, f, textCol);
}

// ---------------------------------------------------------- Halaman utama ---
static void drawTopBar() {
  bool linked = g_wrist.linked;
  g->fillCircle(22, 22, 8, linked ? COL_OK : COL_DANGER);
  char buf[32];
  if (linked) snprintf(buf, sizeof(buf), "HELM  ch%u", g_wrist.channel);
  else        snprintf(buf, sizeof(buf), "MENCARI HELM...");
  textAt(buf, 38, 29, &FreeSans9pt7b, linked ? COL_TEXT : COL_WARN);

  if (g_wrist.battery != 255) {
    snprintf(buf, sizeof(buf), "%s%u%%", g_wrist.charging ? "+" : "", g_wrist.battery);
    uint16_t col = g_wrist.battery <= 10 ? COL_DANGER : (g_wrist.battery <= 20 ? COL_WARN : COL_TEXT);
    textAt(buf, LCD_WIDTH - 14 - textWidth(buf, &FreeSans9pt7b), 29, &FreeSans9pt7b, col);
  }
  g->drawFastHLine(0, 46, LCD_WIDTH, COL_CARD);
}

static void drawVitalCard(int16_t x, const char *label, const char *unit, uint8_t value,
                          bool fresh, uint16_t accent) {
  const int16_t y = 56, w = 166, h = 150;
  g->fillRoundRect(x, y, w, h, 16, COL_CARD);
  textAt(label, x + 14, y + 28, &FreeSans9pt7b, accent);
  char buf[8];
  if (value) snprintf(buf, sizeof(buf), "%u", value);
  else       snprintf(buf, sizeof(buf), "--");
  textCentered(buf, x + w / 2, y + 108, &FreeSansBold18pt7b, fresh ? COL_TEXT : COL_MUTED, 2);
  textCentered(unit, x + w / 2, y + 138, &FreeSans9pt7b, COL_MUTED);
}

static void drawMain(uint32_t now) {
  drawTopBar();

  drawVitalCard(12,  "BPM",  "detak/menit", g_wrist.bpm,  g_wrist.valid, COL_HEART);
  drawVitalCard(190, "SpO2", "% oksigen",   g_wrist.spo2, g_wrist.spo2 > 0, COL_INFO);

  // Keterangan kualitas pengukuran
  const char *hint = "";
  uint16_t hintCol = COL_MUTED;
  if (!g_wrist.contact)       { hint = "Sensor tidak menempel di kulit"; hintCol = COL_WARN; }
  else if (g_wrist.measuring) { hint = "Mengukur..."; }
  else if (!g_wrist.still)    { hint = "Tangan bergerak - tahan diam"; hintCol = COL_WARN; }
  else if (g_wrist.valid)     { hint = "Pengukuran valid"; hintCol = COL_OK; }
  textCentered(hint, LCD_WIDTH / 2, 232, &FreeSans9pt7b, hintCol);

  // Info dari helm
  g->fillRoundRect(12, 246, 344, 88, 14, COL_CARD);
  char buf[48];
  if (g_wrist.linked && g_wrist.haveStatus) {
    const StatusPkt &st = g_wrist.status;
    if (st.temp_x10 != INT16_MIN && st.hum != 255)
      snprintf(buf, sizeof(buf), "Suhu %.1fC   Lembap %u%%", st.temp_x10 / 10.0f, st.hum);
    else
      snprintf(buf, sizeof(buf), "Suhu --   Lembap --");
    textAt(buf, 26, 272, &FreeSans9pt7b, COL_TEXT);

    const char *gasTxt = "Gas: pemanasan";
    uint16_t gasCol = COL_MUTED;
    switch (st.gas_level) {
      case GAS_NORMAL:        gasTxt = "Gas: NORMAL";  gasCol = COL_OK; break;
      case GAS_LEVEL_WARNING: gasTxt = "Gas: WASPADA"; gasCol = COL_WARN; break;
      case GAS_LEVEL_DANGER:  gasTxt = "Gas: BAHAYA";  gasCol = COL_DANGER; break;
    }
    textAt(gasTxt, 26, 298, &FreeSans9pt7b, gasCol);
    if (st.bat_helmet != 255) {
      snprintf(buf, sizeof(buf), "Helm %u%%", st.bat_helmet);
      textAt(buf, 210, 298, &FreeSans9pt7b, st.bat_helmet <= 20 ? COL_WARN : COL_TEXT);
    }

    snprintf(buf, sizeof(buf), "GPS %s", st.gps_fix ? "OK" : "--");
    textAt(buf, 26, 324, &FreeSans9pt7b, st.gps_fix ? COL_TEXT : COL_MUTED);
    bool server = st.flags & STATUS_FLAG_MQTT;
    textAt(server ? "Server OK" : "Server --", 210, 324, &FreeSans9pt7b, server ? COL_OK : COL_WARN);
  } else {
    textCentered(g_wrist.linked ? "Menunggu data helm..." : "Helm tidak terhubung",
                 LCD_WIDTH / 2, 296, &FreeSans9pt7b, COL_WARN);
  }

  // Ringkasan alarm aktif
  uint8_t active = 0;
  for (int c = 1; c < ALARM_COUNT; c++) if (g_wrist.alarmState[c] == ALARM_STATE_ACTIVE) active++;
  if (active) {
    snprintf(buf, sizeof(buf), "! %u alarm aktif", active);
    textCentered(buf, LCD_WIDTH / 2, 356, &FreeSans9pt7b, COL_WARN);
  }

  // Tombol SOS
  if (g_wrist.sos == SOS_SENDING) {
    bool blink = (now / 300) % 2;
    button(BTN_SOS, blink ? COL_DANGER : COL_DARKRED,
           g_wrist.linked ? "MENGIRIM SOS..." : "SOS: CARI HELM...", &FreeSansBold12pt7b, COL_TEXT);
  } else if (g_wrist.sos == SOS_SENT) {
    button(BTN_SOS, COL_DARKRED, "SOS TERKIRIM", &FreeSansBold12pt7b, COL_TEXT);
  } else if (s_sosHoldStart) {
    uint32_t held = now - s_sosHoldStart;
    int16_t pw = (int32_t)BTN_SOS.w * min(held, (uint32_t)SOS_HOLD_MS) / SOS_HOLD_MS;
    g->fillRoundRect(BTN_SOS.x, BTN_SOS.y, BTN_SOS.w, BTN_SOS.h, 18, COL_DARKRED);
    g->fillRoundRect(BTN_SOS.x, BTN_SOS.y, max(pw, (int16_t)36), BTN_SOS.h, 18, COL_DANGER);
    textCentered("TAHAN...", LCD_WIDTH / 2, BTN_SOS.y + 44, &FreeSansBold12pt7b, COL_TEXT);
  } else {
    button(BTN_SOS, COL_DANGER, "SOS (tahan 3 detik)", &FreeSansBold12pt7b, COL_TEXT);
  }
}

// --------------------------------------------------------- Overlay alarm ----
static void drawAlert() {
  Severity sev = severityOf(s_alertCode);
  uint16_t bg = severityColor(sev);
  uint16_t fg = (sev == SEV_CRITICAL) ? COL_TEXT : COL_BG;
  g->fillScreen(bg);
  textCentered("PERINGATAN", LCD_WIDTH / 2, 70, &FreeSansBold12pt7b, fg);
  textCentered(ALARM_TEXT[s_alertCode].title, LCD_WIDTH / 2, 160, &FreeSansBold24pt7b, fg, 1, 56);

  char buf[40] = "";
  int16_t v = g_wrist.alarmValueX10[s_alertCode];
  switch (s_alertCode) {
    case ALARM_HEAT_STRESS: snprintf(buf, sizeof(buf), "Heat index %.1f C", v / 10.0f); break;
    case ALARM_HR_ABNORMAL: snprintf(buf, sizeof(buf), "%d BPM", v / 10); break;
    case ALARM_SPO2_LOW:    snprintf(buf, sizeof(buf), "SpO2 %d %%", v / 10); break;
    case ALARM_IMPACT:
    case ALARM_FALL_DETECTED: snprintf(buf, sizeof(buf), "Benturan %.1f g", v / 10.0f); break;
    case ALARM_BATTERY_LOW: case ALARM_BATTERY_CRITICAL:
    case ALARM_WRIST_BATTERY_LOW: case ALARM_WRIST_BATTERY_CRITICAL:
      snprintf(buf, sizeof(buf), "%d %%", v / 10); break;
    default: break;
  }
  if (buf[0]) textCentered(buf, LCD_WIDTH / 2, 268, &FreeSansBold12pt7b, fg);
  textCentered(ALARM_TEXT[s_alertCode].advice, LCD_WIDTH / 2, 316, &FreeSans9pt7b, fg);
  button(BTN_ALERT_OK, sev == SEV_CRITICAL ? COL_BG : COL_TEXT, "OK", &FreeSansBold12pt7b,
         sev == SEV_CRITICAL ? COL_TEXT : COL_BG);
}

// ------------------------------------------------------ Konfirmasi jatuh ----
static void drawFall(uint32_t now) {
  bool blink = (now / 500) % 2;
  g->fillScreen(blink ? COL_DANGER : COL_DARKRED);
  textCentered("JATUH TERDETEKSI", LCD_WIDTH / 2, 62, &FreeSansBold12pt7b, COL_TEXT);
  textCentered("Apakah Anda\nbaik-baik saja?", LCD_WIDTH / 2, 112, &FreeSansBold18pt7b, COL_TEXT, 1, 44);
  char buf[8];
  snprintf(buf, sizeof(buf), "%u", g_wrist.fallCountdown);
  textCentered(buf, LCD_WIDTH / 2, 262, &FreeSansBold24pt7b, COL_TEXT, 2);
  if (g_wrist.fallCancelPending) button(BTN_FALL_OK, COL_MUTED, "MENGIRIM...", &FreeSansBold18pt7b, COL_BG);
  else                           button(BTN_FALL_OK, COL_OK, "SAYA OK", &FreeSansBold24pt7b, COL_BG);
  textCentered("Jika tidak ditekan, Control Room diberitahu", LCD_WIDTH / 2, 438, &FreeSans9pt7b, COL_TEXT);
}

// ------------------------------------------------------------- Touch --------
static void wake(uint32_t now) {
  s_lastTouchMs = now;
  if (s_brightness != BRIGHTNESS_ACTIVE) {
    s_brightness = BRIGHTNESS_ACTIVE;
    boardSetBrightness(s_brightness);
  }
}

static void onTap(int16_t x, int16_t y) {
  if (s_screen == SCR_ALERT && BTN_ALERT_OK.contains(x, y)) {
    s_screen = SCR_MAIN;
  } else if (s_screen == SCR_FALL && BTN_FALL_OK.contains(x, y) && !g_wrist.fallCancelPending) {
    linkSendFallCancel();
  }
  s_dirty = true;
}

static void handleTouch(uint32_t now) {
  TouchPoint t = boardReadTouch();
  if (t.pressed) {
    bool wasDim = s_brightness != BRIGHTNESS_ACTIVE;
    wake(now);
    if (!s_wasPressed) {
      s_pressX = t.x;
      s_pressY = t.y;
      s_sosTriggered = false;
      // Sentuhan pertama saat layar redup hanya menyalakan layar (kecuali tombol SOS)
      if (s_screen == SCR_MAIN && g_wrist.sos == SOS_IDLE && BTN_SOS.contains(t.x, t.y)) {
        s_sosHoldStart = now;
      } else if (wasDim) {
        s_pressX = -1;
      }
    }
    if (s_sosHoldStart) {
      if (!BTN_SOS.contains(t.x, t.y)) {
        s_sosHoldStart = 0;                  // jari bergeser keluar tombol: batal
      } else if (!s_sosTriggered && now - s_sosHoldStart >= SOS_HOLD_MS) {
        s_sosTriggered = true;
        s_sosHoldStart = 0;
        linkSendSos();
      }
      s_dirty = true;
    }
  } else if (s_wasPressed) {
    if (s_sosHoldStart) { s_sosHoldStart = 0; s_dirty = true; }
    else if (s_pressX >= 0) onTap(s_pressX, s_pressY);
  }
  s_wasPressed = t.pressed;
}

// ------------------------------------------------------------- Publik -------
void uiBegin() {
  g = boardCanvas();
  s_brightness = BRIGHTNESS_ACTIVE;
  s_lastTouchMs = millis();
}

void uiShowBootMessage(const char *line1, const char *line2) {
  if (!(g = boardCanvas())) return;
  g->fillScreen(COL_BG);
  textCentered("Smart Safety\nHelmet", LCD_WIDTH / 2, 170, &FreeSansBold18pt7b, COL_TEXT, 1, 44);
  textCentered(line1, LCD_WIDTH / 2, 290, &FreeSans9pt7b, COL_MUTED);
  textCentered(line2, LCD_WIDTH / 2, 320, &FreeSans9pt7b, COL_MUTED);
  boardFlush();
}

void uiOnAlert(const AlertPkt &a) {
  uint32_t now = millis();
  AlarmCode code = (AlarmCode)a.code;

  if (code == ALARM_FALL_DETECTED) {
    if (a.state == ALARM_STATE_PENDING) {
      s_screen = SCR_FALL;
    } else if (a.state == ALARM_STATE_ACTIVE) {
      s_screen = SCR_ALERT;                  // tidak dibatalkan: jatuh dikonfirmasi
      s_alertCode = code;
    } else if (s_screen == SCR_FALL || (s_screen == SCR_ALERT && s_alertCode == code)) {
      s_screen = SCR_MAIN;                   // dibatalkan / di-acknowledge
    }
    wake(now);
    s_dirty = true;
    return;
  }

  if (a.state == ALARM_STATE_ACTIVE) {
    // Tampilkan overlay jika tidak sedang di layar jatuh, dan alarm baru tidak lebih
    // rendah tingkatnya dari overlay yang sedang tampil.
    bool replace = s_screen == SCR_MAIN ||
                   (s_screen == SCR_ALERT && severityOf(code) >= severityOf(s_alertCode));
    if (replace && code != ALARM_SOS) {      // SOS sudah terlihat di tombol SOS
      s_screen = SCR_ALERT;
      s_alertCode = code;
    }
    if (severityOf(code) >= SEV_HIGH) wake(now);
  } else if (a.state == ALARM_STATE_CLEARED && s_screen == SCR_ALERT && s_alertCode == code) {
    s_screen = SCR_MAIN;
  }
  s_dirty = true;
}

void uiUpdate(uint32_t now) {
  handleTouch(now);

  // Layar redup bila lama tidak disentuh, kecuali saat ada layar alarm
  if (s_screen == SCR_MAIN && s_brightness == BRIGHTNESS_ACTIVE && now - s_lastTouchMs > DIM_AFTER_MS) {
    s_brightness = BRIGHTNESS_DIM;
    boardSetBrightness(s_brightness);
  }

  // Animasi butuh refresh lebih cepat
  bool animating = s_sosHoldStart || s_screen == SCR_FALL || g_wrist.sos == SOS_SENDING;
  uint32_t interval = animating ? 50 : 250;
  if (!s_dirty && now < s_nextDraw) return;
  s_nextDraw = now + interval;
  s_dirty = false;

  g->fillScreen(COL_BG);
  switch (s_screen) {
    case SCR_MAIN:  drawMain(now); break;
    case SCR_ALERT: drawAlert(); break;
    case SCR_FALL:  drawFall(now); break;
  }
  boardFlush();
}
