// Hardware reset of the AMOLED panel and the touch controller, before the display starts.
//
// On this board the reset line of the panel (and the touch chip) is not wired to the ESP32: it comes from
// the TCA9554 I/O expander (pins 0..2, as in the Waveshare demos). The BSP gives the panel "no reset pin", so
// after a software reset of the ESP32 (a USB serial port opened by a PC) the panel and the touch chip keep
// their old state and the screen can stay frozen until a second reset. Pulsing the expander pins first gives
// every boot a clean panel.
#include "ssh_panel.hpp"

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace ssh {
namespace {

constexpr const char *TAG = "SSH:panel";
constexpr uint8_t TCA_ADDR = 0x20;
constexpr uint8_t REG_OUT = 0x01;
constexpr uint8_t REG_CFG = 0x03;       // 1 = input, 0 = output
constexpr uint8_t RESET_PINS = 0x07;    // EXIO0..2: panel, touch (and the pin shared with them)

bool readReg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t &value)
{
    return i2c_master_transmit_receive(dev, &reg, 1, &value, 1, 100) == ESP_OK;
}

bool writeReg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t buf[2] = {reg, value};
    return i2c_master_transmit(dev, buf, 2, 100) == ESP_OK;
}

} // namespace

void panelHardwareReset()
{
    if (bsp_i2c_init() != ESP_OK) {
        return;
    }
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (bus == nullptr || i2c_master_probe(bus, TCA_ADDR, 50) != ESP_OK) {
        return;
    }
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = TCA_ADDR;
    cfg.scl_speed_hz = 100000;
    i2c_master_dev_handle_t dev = nullptr;
    if (i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK) {
        return;
    }
    uint8_t out = 0, dir = 0;
    if (readReg(dev, REG_OUT, out) && readReg(dev, REG_CFG, dir)) {
        out |= RESET_PINS;                                  // released first, so the pulse is clean
        writeReg(dev, REG_OUT, out);
        writeReg(dev, REG_CFG, (uint8_t)(dir & ~RESET_PINS));
        vTaskDelay(pdMS_TO_TICKS(20));
        writeReg(dev, REG_OUT, (uint8_t)(out & ~RESET_PINS)); // reset asserted
        vTaskDelay(pdMS_TO_TICKS(100));
        writeReg(dev, REG_OUT, out);                        // released
        vTaskDelay(pdMS_TO_TICKS(150));                     // the panel needs about 120 ms to start
        ESP_LOGI(TAG, "Panel and touch reset through the I/O expander");
    }
    i2c_master_bus_rm_device(dev);
}

} // namespace ssh
