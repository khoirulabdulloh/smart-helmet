#include "board.h"
#include <Wire.h>
#include "config.h"

static Arduino_DataBus *s_bus = nullptr;
static Arduino_GFX     *s_panel = nullptr;
static Arduino_Canvas  *s_canvas = nullptr;
static uint8_t          s_rev = 1;
static uint8_t          s_touchAddr = 0;
static uint8_t          s_imuAddr = 0;

// ------------------------------------------------------------- I2C helper --
bool i2cProbe(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

static bool i2cWrite(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static bool i2cRead(uint8_t addr, uint8_t reg, uint8_t *buf, uint8_t len) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, len) != len) return false;
  for (uint8_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}

static int i2cRead8(uint8_t addr, uint8_t reg) {
  uint8_t v;
  return i2cRead(addr, reg, &v, 1) ? v : -1;
}

static void i2cSetBits(uint8_t addr, uint8_t reg, uint8_t mask) {
  int v = i2cRead8(addr, reg);
  if (v >= 0) i2cWrite(addr, reg, (uint8_t)v | mask);
}

// ---------------------------------------------------------------- I2C bus --
// Pin I2C dari contoh Waveshare: SDA=15, SCL=14. Definisi board di Arduino core
// menulis kebalikannya, jadi jika expander tidak ditemukan, coba pin ditukar.
static bool i2cBegin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  if (i2cProbe(I2C_ADDR_EXPANDER)) {
    Serial.printf("[I2C] SDA=%d SCL=%d\n", PIN_I2C_SDA, PIN_I2C_SCL);
    return true;
  }
  Wire.end();
  Wire.begin(PIN_I2C_SCL, PIN_I2C_SDA, 400000);
  if (i2cProbe(I2C_ADDR_EXPANDER)) {
    Serial.printf("[I2C] SDA=%d SCL=%d (pin ditukar)\n", PIN_I2C_SCL, PIN_I2C_SDA);
    return true;
  }
  Serial.println("[I2C] IO expander TCA9554 tidak ditemukan!");
  return false;
}

// TCA9554: pin 0-2 mengatur reset/daya layar & touch (urutan sama dengan contoh Waveshare)
static void expanderResetPeripherals() {
  i2cWrite(I2C_ADDR_EXPANDER, 0x03, 0xF8);   // konfigurasi: P0-P2 output, sisanya input
  i2cWrite(I2C_ADDR_EXPANDER, 0x01, 0x00);   // output LOW (reset)
  delay(20);
  i2cWrite(I2C_ADDR_EXPANDER, 0x01, 0x07);   // output HIGH
  delay(120);
}

// --------------------------------------------------------------- Touch -----
static void touchDetect() {
  if (i2cProbe(I2C_ADDR_TOUCH_FT3168)) {
    s_touchAddr = I2C_ADDR_TOUCH_FT3168;
    s_rev = 1;
  } else if (i2cProbe(I2C_ADDR_TOUCH_CST820)) {
    s_touchAddr = I2C_ADDR_TOUCH_CST820;
    s_rev = 2;
    i2cWrite(s_touchAddr, 0xFE, 0x01);       // matikan auto-sleep CST8xx
  } else {
    Serial.println("[TOUCH] chip touch tidak ditemukan");
  }
#if BOARD_REVISION != 0
  s_rev = BOARD_REVISION;
#endif
  Serial.printf("[BOARD] revisi %d (%s), touch @0x%02X\n", s_rev,
                s_rev == 2 ? "CO5300/CST820" : "SH8601/FT3168", s_touchAddr);
}

TouchPoint boardReadTouch() {
  TouchPoint p;
  if (!s_touchAddr) return p;
  uint8_t b[5];
  // Register FT3x68 dan CST8xx sama: 0x02 jumlah jari, 0x03-0x06 koordinat X/Y
  if (!i2cRead(s_touchAddr, 0x02, b, 5)) return p;
  if ((b[0] & 0x0F) == 0) return p;
  p.pressed = true;
  p.x = ((b[1] & 0x0F) << 8) | b[2];
  p.y = ((b[3] & 0x0F) << 8) | b[4];
  return p;
}

// --------------------------------------------------------------- IMU -------
static void imuBegin() {
  for (uint8_t addr : {0x6B, 0x6A}) {
    if (i2cRead8(addr, 0x00) == 0x05) {      // WHO_AM_I QMI8658
      s_imuAddr = addr;
      break;
    }
  }
  if (!s_imuAddr) {
    Serial.println("[IMU] QMI8658 tidak ditemukan - deteksi gerak nonaktif");
    return;
  }
  i2cWrite(s_imuAddr, 0x02, 0x40);           // CTRL1: auto-increment alamat, little endian
  i2cWrite(s_imuAddr, 0x03, 0x16);           // CTRL2: akselerometer ±4 g
  i2cWrite(s_imuAddr, 0x08, 0x01);           // CTRL7: aktifkan akselerometer
  Serial.printf("[IMU] QMI8658 @0x%02X OK\n", s_imuAddr);
}

bool boardImuOk() { return s_imuAddr != 0; }

bool boardReadAccelG(float &magG) {
  if (!s_imuAddr) return false;
  uint8_t b[6];
  if (!i2cRead(s_imuAddr, 0x35, b, 6)) return false;
  const float k = 1.0f / 8192.0f;            // ±4 g
  float x = (int16_t)(b[0] | (b[1] << 8)) * k;
  float y = (int16_t)(b[2] | (b[3] << 8)) * k;
  float z = (int16_t)(b[4] | (b[5] << 8)) * k;
  magG = sqrtf(x * x + y * y + z * z);
  return true;
}

// --------------------------------------------------------------- PMU -------
static void pmuBegin() {
  if (!i2cProbe(I2C_ADDR_PMU)) {
    Serial.println("[PMU] AXP2101 tidak ditemukan");
    return;
  }
  i2cSetBits(I2C_ADDR_PMU, 0x68, 0x01);      // deteksi baterai
  i2cSetBits(I2C_ADDR_PMU, 0x30, 0x01);      // ukur tegangan baterai
  i2cSetBits(I2C_ADDR_PMU, 0x18, 0x08);      // fuel gauge
}

uint8_t boardBatteryPercent() {
  int st = i2cRead8(I2C_ADDR_PMU, 0x00);
  if (st < 0 || !(st & 0x08)) return 255;    // baterai tidak terpasang
  int pct = i2cRead8(I2C_ADDR_PMU, 0xA4);
  return (pct >= 0 && pct <= 100) ? (uint8_t)pct : 255;
}

bool boardIsCharging() {
  int st = i2cRead8(I2C_ADDR_PMU, 0x01);
  return st >= 0 && ((st >> 5) & 0x03) == 0x01;
}

// --------------------------------------------------------------- Layar -----
static bool displayBegin() {
  s_bus = new Arduino_ESP32QSPI(PIN_LCD_CS, PIN_LCD_SCLK, PIN_LCD_SDIO0, PIN_LCD_SDIO1,
                                PIN_LCD_SDIO2, PIN_LCD_SDIO3);
  if (s_rev == 2) {
    s_panel = new Arduino_CO5300(s_bus, GFX_NOT_DEFINED, 0, LCD_WIDTH, LCD_HEIGHT, 16, 0, 0, 0);
  } else {
    s_panel = new Arduino_SH8601(s_bus, GFX_NOT_DEFINED, 0, LCD_WIDTH, LCD_HEIGHT);
  }
  // Framebuffer 368x448x2 = ~330 KB, otomatis dialokasikan di PSRAM
  s_canvas = new Arduino_Canvas(LCD_WIDTH, LCD_HEIGHT, s_panel);
  if (!s_canvas->begin()) {
    Serial.println("[LCD] gagal inisialisasi (PSRAM aktif?)");
    return false;
  }
  s_canvas->fillScreen(RGB565_BLACK);
  s_canvas->flush();
  boardSetBrightness(BRIGHTNESS_ACTIVE);
  return true;
}

void boardSetBrightness(uint8_t level) {
  if (!s_panel) return;
  if (s_rev == 2) static_cast<Arduino_CO5300 *>(s_panel)->setBrightness(level);
  else            static_cast<Arduino_SH8601 *>(s_panel)->setBrightness(level);
}

Arduino_GFX *boardCanvas() { return s_canvas; }
void         boardFlush()  { if (s_canvas) s_canvas->flush(); }
uint8_t      boardRevision() { return s_rev; }

// --------------------------------------------------------------- Publik ----
bool boardBegin() {
  bool ok = i2cBegin();
  if (ok) expanderResetPeripherals();
  touchDetect();
  imuBegin();
  pmuBegin();
  return displayBegin() && ok;
}
