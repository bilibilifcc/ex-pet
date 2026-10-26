#include "network.h"
#include "wifi_settings.h"
#include "lyrics_ui.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_hosted.h"
#include "esp_wifi_remote.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "nvs_flash.h"
#include "freertos/task.h"
#include <atomic>
#include <cstdio>
#include <cstring>

static const char *TAG = "lyrics_wifi";
static LyricsWifiSettings settings;
static bool driver_ready, settings_ready;
static std::atomic<bool> associated{false}, has_ip{false};

static void status(const char *message) {
    ESP_LOGI(TAG, "%s", message);
    if (lvgl_port_lock(100)) {
        lyrics_ui_network_status(message);
        lvgl_port_unlock();
    }
}

static void event(void *, esp_event_base_t base, int32_t id, void *data) {
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto *got = static_cast<ip_event_got_ip_t *>(data);
        associated = true;
        has_ip = true;
        char message[128];
        snprintf(message, sizeof(message), "Wi-Fi: " IPSTR "  |  ws://" IPSTR "/ws",
                 IP2STR(&got->ip_info.ip), IP2STR(&got->ip_info.ip));
        status(message);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        associated = true;
        if (!has_ip) status("Wi-Fi associated; waiting for DHCP...");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        associated = false;
        has_ip = false;
        status("Wi-Fi disconnected; reconnecting...");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        has_ip = false;
        status("Wi-Fi address lost; waiting for DHCP...");
    }
}

esp_err_t network_host_prepare() {
    // P4 v1.3 origin/main：GPIO53 释放 C5 BOOT，GPIO54 由 Hosted 控制 EN。
    gpio_config_t boot = {};
    boot.pin_bit_mask = 1ULL << 53;
    boot.mode = GPIO_MODE_OUTPUT;
    boot.pull_up_en = GPIO_PULLUP_ENABLE;
    esp_err_t ret = gpio_set_level(GPIO_NUM_53, 1);
    if (ret == ESP_OK) ret = gpio_config(&boot);
    if (ret != ESP_OK) return ret;
    ret = nvs_flash_init();
    if (ret != ESP_OK) return ret; // 不自动擦除已有 NVS。
    ret = esp_hosted_init();
    if (ret != ESP_OK) return ret;
    ret = esp_netif_init();
    if (ret != ESP_OK) return ret;
    ret = esp_event_loop_create_default();
    if (ret != ESP_OK) return ret;
    if (!esp_netif_create_default_wifi_sta()) return ESP_ERR_NO_MEM;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_remote_init(&cfg);
    if (ret != ESP_OK) return ret;
    ret = esp_wifi_remote_set_storage(WIFI_STORAGE_RAM);
    if (ret != ESP_OK) return ret;
    ret = esp_wifi_remote_set_mode(WIFI_MODE_STA);
    driver_ready = ret == ESP_OK;
    return ret;
}

esp_err_t network_load_settings(const char *path) {
    settings_ready = false;
    FILE *file = fopen(path, "rb");
    if (!file) return ESP_ERR_NOT_FOUND;
    char buffer[1026] = {};
    size_t size = fread(buffer, 1, sizeof(buffer) - 1, file);
    bool failed = ferror(file);
    fclose(file);
    if (failed || !size || size > 1024) return ESP_ERR_INVALID_SIZE;
    const char *json = buffer;
    if (size >= 3 && !memcmp(buffer, "\xEF\xBB\xBF", 3)) { json += 3; size -= 3; }
    auto *root = cJSON_ParseWithLengthOpts(json, size + 1, nullptr, true);
    settings_ready = lyrics_wifi_settings(root, settings);
    cJSON_Delete(root);
    memset(buffer, 0, sizeof(buffer));
    return settings_ready ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static void reconnect(void *) {
    while (true) {
        // 关联成功后交给 DHCP 获取地址，不能在此阶段再次触发无线连接。
        if (!associated) {
            esp_err_t ret = esp_wifi_remote_connect();
            if (ret != ESP_OK) ESP_LOGW(TAG, "Wi-Fi 连接未就绪：%s", esp_err_to_name(ret));
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

esp_err_t network_start() {
    if (!driver_ready) {
        status("C5 Hosted unavailable; check firmware and SDIO wiring.");
        return ESP_ERR_INVALID_STATE;
    }
    if (!settings_ready) {
        status("Copy wifi.json to SD card, safely eject, then restart.");
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t ret = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event, nullptr);
    if (ret != ESP_OK) return ret;
    ret = esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, event, nullptr);
    if (ret != ESP_OK) return ret;
    wifi_config_t config = {};
    memcpy(config.sta.ssid, settings.ssid, strlen(settings.ssid));
    memcpy(config.sta.password, settings.password, strlen(settings.password));
    ret = esp_wifi_remote_set_config(WIFI_IF_STA, &config);
    settings = {};
    config = {};
    if (ret != ESP_OK) return ret;
    ret = esp_wifi_remote_start();
    if (ret != ESP_OK) return ret;
    status("Connecting to Wi-Fi...");
    return xTaskCreate(reconnect, "wifi_reconnect", 4096, nullptr, 3, nullptr) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
