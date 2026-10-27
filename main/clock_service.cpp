#include "clock_service.h"
#include "app_ui.h"
#include "esp_event.h"
#include "esp_netif_sntp.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <atomic>
#include <cstdlib>
#include <ctime>

namespace {
const char *TAG = "clock";
std::atomic<bool> synchronized{false}, online{false};
std::atomic<QueueHandle_t> requests{nullptr};
bool sntp_ready;

void synced(timeval *) { synchronized = true; }
void ip_event(void *, esp_event_base_t, int32_t id, void *) {
    if (id == IP_EVENT_STA_GOT_IP) online = true;
    else if (id == IP_EVENT_STA_LOST_IP) online = false;
}

esp_err_t save(ClockStyle style) {
    nvs_handle_t handle;
    esp_err_t ret = nvs_open("tick_clock", NVS_READWRITE, &handle);
    if (ret != ESP_OK) return ret;
    ret = nvs_set_u8(handle, "style", static_cast<uint8_t>(style));
    if (ret == ESP_OK) ret = nvs_commit(handle);
    nvs_close(handle);
    return ret;
}

void worker(void *arg) {
    auto queue = static_cast<QueueHandle_t>(arg);
    bool was_online = false;
    while (true) {
        ClockStyle style;
        if (xQueueReceive(queue, &style, pdMS_TO_TICKS(500)) == pdTRUE) {
            esp_err_t ret = save(style);
            if (ret != ESP_OK) ESP_LOGW(TAG, "时钟风格保存失败：%s", esp_err_to_name(ret));
            // 完成确认必须交付，避免界面一直停留在“正在保存”。
            lvgl_port_lock(0);
            app_ui_clock_style_saved(style, ret == ESP_OK);
            lvgl_port_unlock();
        }
        bool connected = online.load();
        if (sntp_ready && connected && !was_online) {
            esp_err_t ret = esp_netif_sntp_start();
            if (ret != ESP_OK) {
                ESP_LOGW(TAG, "网络校时尚未启动：%s", esp_err_to_name(ret));
                continue;
            }
            ESP_LOGI(TAG, "已启动网络校时，时区 UTC+8");
        }
        was_online = connected;
    }
}
} // namespace

ClockStyle clock_service_load_style() {
    uint8_t value = 0;
    nvs_handle_t handle;
    if (nvs_open("tick_clock", NVS_READONLY, &handle) == ESP_OK) {
        if (nvs_get_u8(handle, "style", &value) != ESP_OK) value = 0;
        nvs_close(handle);
    }
    auto style = static_cast<ClockStyle>(value);
    return clock_style_valid(style) ? style : ClockStyle::Minimal;
}

esp_err_t clock_service_start(bool network_ready) {
    if (requests.load()) return ESP_ERR_INVALID_STATE;
    // POSIX 时区符号与 UTC 偏移相反；中国标准时间 UTC+8，不使用夏令时。
    setenv("TZ", "CST-8", 1);
    tzset();
    if (network_ready) {
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
        config.start = false;
        config.wait_for_sync = false;
        config.sync_cb = synced;
        esp_err_t ret = esp_netif_sntp_init(&config);
        if (ret == ESP_OK) {
            ret = esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, ip_event, nullptr);
            if (ret == ESP_OK) sntp_ready = true;
            else esp_netif_sntp_deinit();
        }
        if (ret != ESP_OK) ESP_LOGW(TAG, "网络校时初始化失败：%s", esp_err_to_name(ret));
    }
    QueueHandle_t queue = xQueueCreate(2, sizeof(ClockStyle));
    if (!queue) return ESP_ERR_NO_MEM;
    if (xTaskCreate(worker, "clock_service", 4096, queue, 2, nullptr) != pdPASS) {
        vQueueDelete(queue);
        return ESP_ERR_NO_MEM;
    }
    requests = queue;
    return ESP_OK;
}

bool clock_service_save_style(ClockStyle style) {
    auto queue = requests.load();
    return queue && clock_style_valid(style) && xQueueSend(queue, &style, 0) == pdTRUE;
}

bool clock_service_time_ready() { return synchronized.load(); }
