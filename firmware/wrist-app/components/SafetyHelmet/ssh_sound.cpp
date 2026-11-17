#include "ssh_sound.hpp"
#include <cmath>
#include <cstdint>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "bsp_board_extra.h"

namespace ssh {
namespace {

constexpr const char *TAG = "SSH:sound";
constexpr uint32_t kRate = CODEC_DEFAULT_SAMPLE_RATE;   // 16 kHz, stereo, 16 bit
constexpr int kMaxMs = 15000;                           // never beep longer than this

volatile int s_severity = -1;     // -1 = silent
volatile uint32_t s_start_ms = 0;
TaskHandle_t s_task = nullptr;

// Plays one tone; returns false if a stop was requested meanwhile.
bool tone(int freq_hz, int ms)
{
    static int16_t buf[2 * 320];                 // 320 stereo frames = 20 ms
    const int frames_total = kRate * ms / 1000;
    static float phase = 0;
    const float step = 2.0f * (float)M_PI * freq_hz / kRate;
    for (int done = 0; done < frames_total; done += 320) {
        if (s_severity < 0) {
            return false;
        }
        for (int i = 0; i < 320; i++) {
            const int16_t v = (int16_t)(sinf(phase) * 26000);
            phase += step;
            if (phase > 2.0f * (float)M_PI) phase -= 2.0f * (float)M_PI;
            buf[2 * i] = v;
            buf[2 * i + 1] = v;
        }
        size_t written = 0;
        bsp_extra_i2s_write(buf, sizeof(buf), &written, 100);
    }
    return true;
}

bool pause(int ms)
{
    for (int t = 0; t < ms; t += 20) {
        if (s_severity < 0) return false;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}

void soundTask(void *)
{
    for (;;) {
        const int sev = s_severity;
        if (sev < 0) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        if (!bsp_extra_codec_pa_is_enabled()) {
            // Another app closed the codec: reopen it for the alarm
            if (bsp_extra_codec_dev_resume() != ESP_OK) {
                ESP_LOGW(TAG, "Speaker unavailable");
                s_severity = -1;
                continue;
            }
        }
        bsp_extra_codec_volume_set(100, nullptr);
        bsp_extra_codec_mute_set(false);

        bool ok = true;
        if (sev >= SEV_CRITICAL) {            // three fast high beeps, pause
            for (int i = 0; i < 3 && ok; i++) ok = tone(2400, 150) && pause(100);
            ok = ok && pause(500);
        } else if (sev >= SEV_HIGH) {         // two beeps, pause
            for (int i = 0; i < 2 && ok; i++) ok = tone(1800, 200) && pause(150);
            ok = ok && pause(900);
        } else {                              // one short beep, once
            tone(1400, 200);
            s_severity = -1;
            continue;
        }
        if (!ok || (esp_timer_get_time() / 1000 - s_start_ms) > kMaxMs) {
            s_severity = -1;
        }
    }
}

} // namespace

void soundStart(Severity severity)
{
    if (s_task == nullptr) {
        if (xTaskCreate(soundTask, "ssh_sound", 4096, nullptr, 4, &s_task) != pdPASS) {
            ESP_LOGW(TAG, "Sound task failed to start");
            return;
        }
    }
    s_start_ms = (uint32_t)(esp_timer_get_time() / 1000);
    s_severity = (int)severity;
}

void soundStop()
{
    s_severity = -1;
}

} // namespace ssh
