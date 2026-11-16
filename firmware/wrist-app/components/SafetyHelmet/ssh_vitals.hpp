// =============================================================================
//  Vitals: MAX30102 (BPM, SpO2) on the board I2C bus + QMI8658 stillness check.
//  Runs inside the Safety Helmet service task.
// =============================================================================
#pragma once
#include <cstdint>
#include "driver/i2c_master.h"

namespace ssh {

struct VitalsData {
    bool     sensor_ok = false;   // MAX30102 found
    bool     imu_ok = false;      // QMI8658 found
    bool     measuring = true;    // first 4-second window not complete yet
    bool     contact = false;     // sensor touches the skin
    bool     still = false;       // hand still during the window
    bool     valid = false;       // bpm can be trusted
    uint8_t  bpm = 0;
    uint8_t  spo2 = 0;            // 0 = not valid
    uint32_t ir_level = 0;
};

class Vitals {
public:
    bool begin(i2c_master_bus_handle_t bus);
    void update(uint32_t now_ms);           // call every ~10 ms
    const VitalsData &data() const { return _data; }
    // Latest acceleration per axis in g (for the wrist-raise wake). false until the IMU delivered data.
    bool accel(float &x, float &y, float &z) const
    {
        x = _ax; y = _ay; z = _az;
        return _acc_filled > 0;
    }

private:
    bool initSensor();
    bool readFifo();
    void sampleImu();
    void compute();
    float stillnessDeviation() const;

    i2c_master_bus_handle_t _bus = nullptr;
    i2c_master_dev_handle_t _max = nullptr;
    i2c_master_dev_handle_t _imu = nullptr;
    VitalsData _data;
    uint32_t _next_fifo = 0, _next_imu = 0, _retry_at = 0;

    static constexpr int N = 100;           // must match SSH_VITAL_WINDOW
    uint32_t _ir_ring[N] = {}, _red_ring[N] = {};
    uint32_t _ir_buf[N] = {}, _red_buf[N] = {};
    uint16_t _head = 0, _filled = 0, _new_samples = 0;
    float    _acc_ring[N] = {};
    float    _ax = 0, _ay = 0, _az = 0;
    uint16_t _acc_head = 0, _acc_filled = 0;

    uint8_t  _hr_hist[5] = {}, _spo2_hist[5] = {};
    uint8_t  _hr_n = 0, _hr_i = 0, _spo2_n = 0, _spo2_i = 0;
};

} // namespace ssh
