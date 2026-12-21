#include "display_power.h"
#include "battery.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include <lvgl.h>
#include <algorithm>
#include <atomic>
#include <mutex>

namespace {
std::mutex lock;
DisplayPowerState view;
QueueHandle_t requests;
TaskHandle_t task;
std::atomic<uint32_t> activity_ms{0};
std::atomic<bool> timing_active{false};
std::atomic<bool> dimmed{false}, screen_off{false};
void (*display_visibility)(bool);
uint32_t now_ms() { return uint32_t(esp_timer_get_time() / 1000); }
bool valid(const DisplayPowerSettings &s) {
    return s.brightness >= 10 && s.brightness <= 100 && s.dim_seconds <= 3600 && s.off_seconds <= 3600 && s.awake_on_usb <= 1;
}
esp_err_t save(const DisplayPowerSettings &settings) {
    nvs_handle_t handle;
    esp_err_t result = nvs_open("tick_display", NVS_READWRITE, &handle);
    if (result != ESP_OK) return result;
    result = nvs_set_blob(handle, "settings_v2", &settings, sizeof(settings));
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}
void activity(lv_event_t *event) {
    if (lv_event_get_code(event) != LV_EVENT_PRESSED && lv_event_get_code(event) != LV_EVENT_PRESSING &&
        lv_event_get_code(event) != LV_EVENT_RELEASED) return;
    const bool waking = dimmed.load() || screen_off.load();
    activity_ms.store(now_ms());
    if (task) xTaskNotifyGive(task);
    if (waking && lv_event_get_code(event) == LV_EVENT_PRESSED) {
        auto *input = static_cast<lv_indev_t *>(lv_event_get_user_data(event));
        lv_indev_wait_release(input);
        lv_indev_stop_processing(input);
    }
}
void worker(void *) {
    DisplayPowerSettings settings;
    { std::lock_guard<std::mutex> guard(lock); settings = view.settings; }
    uint32_t save_at = 0;
    bool dirty = false;
    int previous = -1;
    bool held = false;
    for (;;) {
        DisplayPowerSettings next;
        if (xQueueReceive(requests, &next, 0) == pdTRUE) {
            settings = next; dirty = true; save_at = now_ms() + 750;
            activity_ms.store(now_ms());
        }
        BatteryState power;
        const bool powered = settings.awake_on_usb && battery_snapshot(power) && power.available && power.usb_power;
        const bool awake = powered || timing_active.load();
        if (held && !awake) activity_ms.store(now_ms());
        held = awake;
        const auto last = activity_ms.load();
        const uint32_t idle = held ? 0 : now_ms() - last;
        const bool off = settings.off_seconds && idle >= settings.off_seconds * 1000;
        const bool dim = !off && settings.dim_seconds && idle >= settings.dim_seconds * 1000;
        int brightness = off ? 0 : dim ? std::min<uint32_t>(5, settings.brightness) : settings.brightness;
        if (brightness != previous) {
            esp_err_t result = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, brightness * 1023 / 100);
            if (result == ESP_OK) result = ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
            if (result == ESP_OK) {
                previous = brightness;
                const bool was_off = screen_off.exchange(off);
                dimmed.store(dim);
                { std::lock_guard<std::mutex> guard(lock); view.dimmed = dim; view.screen_off = off; }
                if (off != was_off && display_visibility) {
                    lvgl_port_lock(0); display_visibility(!off); lvgl_port_unlock();
                }
            } else {
                std::lock_guard<std::mutex> guard(lock);
                view.message = "亮度调整失败，请重试";
            }
        }
        if (dirty && int32_t(now_ms() - save_at) >= 0) {
            const auto result = save(settings);
            dirty = false;
            std::lock_guard<std::mutex> guard(lock);
            // 新的拖动可能发生在NVS写入期间，不覆盖新设置的待保存状态。
            DisplayPowerSettings queued;
            if (xQueuePeek(requests, &queued, 0) != pdTRUE) {
                view.saved = result == ESP_OK;
                view.message = result == ESP_OK ? "设置已保存" : "保存失败，重启后可能恢复原设置";
            }
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
    }
}
}

void display_power_timing_active(bool active) {
    if (timing_active.exchange(active) != active && task) xTaskNotifyGive(task);
}

esp_err_t display_power_start(gpio_num_t backlight, void (*visibility)(bool)) {
    if (task) return ESP_ERR_INVALID_STATE;
    DisplayPowerSettings initial;
    nvs_handle_t handle;
    if (nvs_open("tick_display", NVS_READONLY, &handle) == ESP_OK) {
        DisplayPowerSettings stored;
        size_t size = sizeof(stored);
        const auto result = nvs_get_blob(handle, "settings_v2", &stored, &size);
        if (result == ESP_OK && size == sizeof(stored) && valid(stored)) {
            initial = stored;
        } else if (result == ESP_ERR_NVS_NOT_FOUND) {
            uint32_t old[3]{};
            size = sizeof(old);
            if (nvs_get_blob(handle, "settings_v1", old, &size) == ESP_OK && size == sizeof(old)) {
                DisplayPowerSettings migrated{old[0], old[1], old[2], 0};
                if (valid(migrated)) initial = migrated;
            }
        }
        nvs_close(handle);
    }
    { std::lock_guard<std::mutex> guard(lock); view.settings = initial; }
    // 原理图U6 SY7200AABC EN/PWM，厂商允许20kHz~1MHz；GPIO30为既有背光控制脚。
    ledc_timer_config_t timer{};
    timer.speed_mode = LEDC_LOW_SPEED_MODE; timer.timer_num = LEDC_TIMER_0;
    timer.duty_resolution = LEDC_TIMER_10_BIT; timer.freq_hz = 25000; timer.clk_cfg = LEDC_USE_XTAL_CLK;
    esp_err_t result = ledc_timer_config(&timer);
    if (result != ESP_OK) return result;
    ledc_channel_config_t channel{};
    channel.gpio_num = backlight; channel.speed_mode = LEDC_LOW_SPEED_MODE;
    channel.channel = LEDC_CHANNEL_0; channel.timer_sel = LEDC_TIMER_0;
    channel.duty = initial.brightness * 1023 / 100;
    result = ledc_channel_config(&channel);
    if (result != ESP_OK) return result;
    requests = xQueueCreate(1, sizeof(DisplayPowerSettings));
    if (!requests) return ESP_ERR_NO_MEM;
    display_visibility = visibility;
    activity_ms.store(now_ms());
    if (xTaskCreateWithCaps(worker, "display_power", 6144, nullptr, 3, &task,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vQueueDelete(requests); requests = nullptr; return ESP_ERR_NO_MEM;
    }
    { std::lock_guard<std::mutex> guard(lock); view.ready = true; view.message = "设置已保存"; }
    lvgl_port_lock(0);
    for (auto *input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input)) {
        if (lv_indev_get_type(input) == LV_INDEV_TYPE_POINTER)
            lv_indev_add_event_cb(input, activity, LV_EVENT_ALL, input);
    }
    lvgl_port_unlock();
    ESP_LOGI("display_power", "背光PWM 25kHz，亮度%u%%，暗屏%us，熄屏%us",
        unsigned(initial.brightness), unsigned(initial.dim_seconds), unsigned(initial.off_seconds));
    return ESP_OK;
}
bool display_power_snapshot(DisplayPowerState &state) {
    std::lock_guard<std::mutex> guard(lock); state = view; return true;
}
bool display_power_configure(const DisplayPowerSettings &settings) {
    std::lock_guard<std::mutex> guard(lock);
    if (!view.ready || !valid(settings) || !requests) return false;
    if (xQueueOverwrite(requests, &settings) != pdTRUE) return false;
    view.settings = settings; view.saved = false; view.message = "正在保存…";
    xTaskNotifyGive(task); return true;
}
