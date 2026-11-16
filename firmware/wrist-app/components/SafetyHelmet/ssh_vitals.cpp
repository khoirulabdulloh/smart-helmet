#include "ssh_vitals.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ssh_config.h"

// From spo2_algorithm.cpp (not including its header: it defines static buffers)
void maxim_heart_rate_and_oxygen_saturation(uint32_t *pun_ir_buffer, int32_t n_ir_buffer_length,
                                            uint32_t *pun_red_buffer, int32_t *pn_spo2,
                                            int8_t *pch_spo2_valid, int32_t *pn_heart_rate,
                                            int8_t *pch_hr_valid);

static const char *TAG = "SSH:vitals";

namespace ssh {

static_assert(SSH_VITAL_WINDOW == 100, "Vitals::N must match SSH_VITAL_WINDOW");

// ------------------------------------------------------------- I2C helpers --
static bool regWrite(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t val)
{
    const uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(dev, buf, 2, 50) == ESP_OK;
}

static bool regRead(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *out, size_t len)
{
    return i2c_master_transmit_receive(dev, &reg, 1, out, len, 50) == ESP_OK;
}

static i2c_master_dev_handle_t addDevice(i2c_master_bus_handle_t bus, uint16_t addr)
{
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = addr;
    cfg.scl_speed_hz = 400000;
    i2c_master_dev_handle_t dev = nullptr;
    if (i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK) {
        return nullptr;
    }
    return dev;
}

// ---------------------------------------------------------------- MAX30102 --
// Registers
static constexpr uint8_t R_FIFO_WR = 0x04, R_FIFO_OVF = 0x05, R_FIFO_RD = 0x06, R_FIFO_DATA = 0x07;
static constexpr uint8_t R_FIFO_CFG = 0x08, R_MODE = 0x09, R_SPO2_CFG = 0x0A;
static constexpr uint8_t R_LED1 = 0x0C, R_LED2 = 0x0D, R_PART_ID = 0xFF;

bool Vitals::initSensor()
{
    if (_max == nullptr) {
        if (i2c_master_probe(_bus, SSH_MAX30102_ADDR, 50) != ESP_OK) {
            return false;
        }
        _max = addDevice(_bus, SSH_MAX30102_ADDR);
        if (_max == nullptr) {
            return false;
        }
    }
    uint8_t id = 0;
    if (!regRead(_max, R_PART_ID, &id, 1) || id != 0x15) {
        ESP_LOGW(TAG, "MAX30102 part id 0x%02x (expected 0x15)", id);
        return false;
    }
    regWrite(_max, R_MODE, 0x40);                  // reset
    for (int i = 0; i < 20; i++) {
        uint8_t m = 0x40;
        regRead(_max, R_MODE, &m, 1);
        if (!(m & 0x40)) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    bool ok = regWrite(_max, R_FIFO_CFG, 0x5F)     // average 4 samples, FIFO rollover
              && regWrite(_max, R_SPO2_CFG, 0x27)  // ADC 4096 nA, 100 sps, 411 us -> 25 sps after averaging
              && regWrite(_max, R_LED1, SSH_MAX30102_LED_CURRENT)   // red
              && regWrite(_max, R_LED2, SSH_MAX30102_LED_CURRENT)   // IR
              && regWrite(_max, R_FIFO_WR, 0) && regWrite(_max, R_FIFO_OVF, 0) && regWrite(_max, R_FIFO_RD, 0)
              && regWrite(_max, R_MODE, 0x03);     // SpO2 mode (red + IR)
    _head = _filled = _new_samples = 0;
    return ok;
}

bool Vitals::readFifo()
{
    uint8_t wr = 0, rd = 0, ovf = 0;
    if (!regRead(_max, R_FIFO_WR, &wr, 1) || !regRead(_max, R_FIFO_OVF, &ovf, 1) ||
            !regRead(_max, R_FIFO_RD, &rd, 1)) {
        return false;
    }
    int n = ((wr & 0x1F) - (rd & 0x1F)) & 0x1F;
    if (n == 0 && (ovf & 0x1F)) {
        n = 32;
    }
    while (n > 0) {
        const int chunk = std::min(n, 16);
        uint8_t buf[16 * 6];
        if (!regRead(_max, R_FIFO_DATA, buf, chunk * 6)) {
            return false;
        }
        for (int i = 0; i < chunk; i++) {
            const uint8_t *p = buf + i * 6;
            _red_ring[_head] = ((uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]) & 0x3FFFF;
            _ir_ring[_head] = ((uint32_t)p[3] << 16 | (uint32_t)p[4] << 8 | p[5]) & 0x3FFFF;
            _head = (_head + 1) % N;
            if (_filled < N) {
                _filled++;
            }
            _new_samples++;
        }
        n -= chunk;
    }
    return true;
}

// ----------------------------------------------------------------- QMI8658 --
// Raw register access. The Gravitysphere app may reconfigure or switch off the
// accelerometer, so the range/endianness is read back and the sensor re-enabled.
void Vitals::sampleImu()
{
    if (_imu == nullptr) {
        return;
    }
    uint8_t ctrl[7] = {};                           // CTRL1 (0x02) .. CTRL7 (0x08)
    if (!regRead(_imu, 0x02, ctrl, 7)) {
        return;
    }
    if (!(ctrl[0] & 0x40)) {                        // need register auto-increment
        regWrite(_imu, 0x02, (uint8_t)(ctrl[0] | 0x40));
        return;
    }
    if ((ctrl[1] & 0x0F) == 0) {                    // accelerometer ODR not set
        regWrite(_imu, 0x03, 0x16);                 // +-4 g
        return;
    }
    if (!(ctrl[6] & 0x01)) {                        // accelerometer disabled (e.g. by Gravitysphere)
        regWrite(_imu, 0x08, (uint8_t)(ctrl[6] | 0x01));
        return;
    }
    static const float LSB_PER_G[4] = {16384.0f, 8192.0f, 4096.0f, 2048.0f};
    const float k = 1.0f / LSB_PER_G[(ctrl[1] >> 4) & 0x03];
    // Measured on the real board (2026-11-16): CTRL1 reads 0x60 (BE bit set) but the accel data
    // is little-endian (decoding it that way gives ~1 g at rest), so the BE bit is ignored.
    const bool big_endian = false;
    uint8_t b[6];
    if (!regRead(_imu, 0x35, b, 6)) {
        return;
    }
    static int s_dbg = 0;
    if (s_dbg < 3 && ++s_dbg == 3) {               // one-time diagnostics of the IMU setup
        ESP_LOGI(TAG, "QMI8658 CTRL1..7 = %02x %02x %02x %02x %02x %02x %02x, raw %02x %02x %02x %02x %02x %02x",
                 ctrl[0], ctrl[1], ctrl[2], ctrl[3], ctrl[4], ctrl[5], ctrl[6], b[0], b[1], b[2], b[3], b[4], b[5]);
    }
    auto axis = [&](int i) -> float {
        const int16_t v = big_endian ? (int16_t)(b[i] << 8 | b[i + 1]) : (int16_t)(b[i + 1] << 8 | b[i]);
        return v * k;
    };
    const float x = axis(0), y = axis(2), z = axis(4);
    _ax = x; _ay = y; _az = z;
    _acc_ring[_acc_head] = sqrtf(x * x + y * y + z * z);
    _acc_head = (_acc_head + 1) % N;
    if (_acc_filled < N) {
        _acc_filled++;
    }
}

float Vitals::stillnessDeviation() const
{
    if (_acc_filled < N / 2) {
        return 1.0f;
    }
    float mean = 0;
    for (int i = 0; i < _acc_filled; i++) {
        mean += _acc_ring[i];
    }
    mean /= _acc_filled;
    float dev = 0;
    for (int i = 0; i < _acc_filled; i++) {
        dev += fabsf(_acc_ring[i] - mean);
    }
    return dev / _acc_filled;
}

// ------------------------------------------------------------ Calculation --
static uint8_t median(const uint8_t *v, uint8_t n)
{
    if (n == 0) {
        return 0;
    }
    if (n > 5) {
        n = 5;
    }
    uint8_t s[5] = {};
    for (uint8_t i = 0; i < n; i++) {           // insertion sort (n <= 5)
        uint8_t x = v[i];
        uint8_t j = i;
        while (j > 0 && s[j - 1] > x) {
            s[j] = s[j - 1];
            j--;
        }
        s[j] = x;
    }
    return s[n / 2];
}

void Vitals::compute()
{
    uint64_t ir_sum = 0;
    for (int i = 0; i < N; i++) {
        const int k = (_head + i) % N;              // chronological order
        _ir_buf[i] = _ir_ring[k];
        _red_buf[i] = _red_ring[k];
        ir_sum += _ir_buf[i];
    }
    const uint32_t ir_mean = ir_sum / N;
    const bool contact = ir_mean >= SSH_SKIN_CONTACT_IR_MIN;
    const bool still = _imu ? (stillnessDeviation() < SSH_STILL_DEVIATION_G) : true;

    int32_t spo2 = 0, hr = 0;
    int8_t spo2_valid = 0, hr_valid = 0;
    if (contact) {
        maxim_heart_rate_and_oxygen_saturation(_ir_buf, N, _red_buf, &spo2, &spo2_valid, &hr, &hr_valid);
    }
    const bool hr_ok = contact && still && hr_valid && hr >= 30 && hr <= 220;
    const bool spo2_ok = contact && still && spo2_valid && spo2 >= 70 && spo2 <= 100;
    if (hr_ok) {
        _hr_hist[_hr_i] = (uint8_t)hr;
        _hr_i = (_hr_i + 1) % 5;
        _hr_n = std::min<uint8_t>(_hr_n + 1, 5);
    }
    if (spo2_ok) {
        _spo2_hist[_spo2_i] = (uint8_t)spo2;
        _spo2_i = (_spo2_i + 1) % 5;
        _spo2_n = std::min<uint8_t>(_spo2_n + 1, 5);
    }
    if (!contact) {
        _hr_n = _hr_i = _spo2_n = _spo2_i = 0;
    }

    _data.ir_level = ir_mean;
    _data.contact = contact;
    _data.still = still;
    _data.measuring = false;
    _data.valid = hr_ok;
    _data.bpm = hr_ok ? median(_hr_hist, _hr_n) : (contact ? _data.bpm : 0);
    _data.spo2 = spo2_ok ? median(_spo2_hist, _spo2_n) : 0;
}

// ----------------------------------------------------------------- Public --
bool Vitals::begin(i2c_master_bus_handle_t bus)
{
    _bus = bus;
    for (uint16_t addr : {0x6B, 0x6A}) {
        if (i2c_master_probe(_bus, addr, 50) == ESP_OK) {
            i2c_master_dev_handle_t dev = addDevice(_bus, addr);
            uint8_t who = 0;
            if (dev && regRead(dev, 0x00, &who, 1) && who == 0x05) {
                _imu = dev;
                break;
            }
            if (dev) {
                i2c_master_bus_rm_device(dev);
            }
        }
    }
    _data.imu_ok = _imu != nullptr;
    _data.sensor_ok = initSensor();
    ESP_LOGI(TAG, "MAX30102 %s, QMI8658 %s", _data.sensor_ok ? "OK" : "NOT FOUND",
             _data.imu_ok ? "OK" : "NOT FOUND");
    return _data.sensor_ok;
}

void Vitals::update(uint32_t now)
{
    if ((int32_t)(now - _next_imu) >= 0) {
        _next_imu = now + 40;                       // 25 Hz
        sampleImu();
    }

    if (!_data.sensor_ok) {
        if ((int32_t)(now - _retry_at) >= 0) {
            _retry_at = now + 5000;
            _data.sensor_ok = initSensor();
        }
        _data.contact = _data.valid = false;
        _data.bpm = _data.spo2 = 0;
        return;
    }

    if ((int32_t)(now - _next_fifo) >= 0) {
        _next_fifo = now + 200;                     // FIFO holds 32 samples = 1.28 s at 25 sps
        if (!readFifo()) {
            ESP_LOGW(TAG, "MAX30102 read failed, retrying");
            _data.sensor_ok = false;
            _retry_at = now + 2000;
            return;
        }
    }

    if (_filled < N) {
        _data.measuring = true;
        return;
    }
    if (_new_samples >= 25) {                       // recompute every second, 4 s window
        _new_samples = 0;
        compute();
    }
}

} // namespace ssh
