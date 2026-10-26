#include "network.h"
#include "wifi_settings.h"
#include "app_ui.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_hosted.h"
#include "esp_wifi_remote.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace {
const char *TAG = "lyrics_wifi";
LyricsWifiSettings boot_settings, active_settings;
bool driver_ready, settings_ready, needs_save;
std::atomic<bool> associated{false}, has_ip{false}, scan_done{false};
std::atomic<uint32_t> ip_address{0}, scan_result{0};
std::atomic<int> disconnect_reason{0};
enum class CommandKind { Scan, Connect };
struct Command { CommandKind kind; LyricsWifiSettings credentials; };
std::atomic<QueueHandle_t> commands{nullptr};
AppWifiState view;

bool load_saved() {
    nvs_handle_t handle;
    if (nvs_open("tick_wifi", NVS_READONLY, &handle) != ESP_OK) return false;
    LyricsWifiSettings stored;
    size_t size = sizeof(stored);
    esp_err_t ret = nvs_get_blob(handle, "station_v1", &stored, &size);
    nvs_close(handle);
    bool valid = ret == ESP_OK && size == sizeof(stored) &&
        memchr(stored.ssid, 0, sizeof(stored.ssid)) && memchr(stored.password, 0, sizeof(stored.password)) &&
        lyrics_wifi_credentials(stored.ssid, stored.password, boot_settings);
    stored = {};
    return valid;
}

esp_err_t save_network() {
    nvs_handle_t handle;
    esp_err_t ret = nvs_open("tick_wifi", NVS_READWRITE, &handle);
    if (ret != ESP_OK) return ret;
    // 一条原子记录保存整组凭据，避免新 SSID 配上旧密码。
    ret = nvs_set_blob(handle, "station_v1", &active_settings, sizeof(active_settings));
    if (ret == ESP_OK) ret = nvs_commit(handle);
    nvs_close(handle);
    return ret;
}

void publish() {
    if (lvgl_port_lock(1000)) {
        app_ui_update_wifi(view);
        lvgl_port_unlock();
    }
}

void event(void *, esp_event_base_t base, int32_t id, void *data) {
    // 事件回调只更新原子状态；RPC、扫描结果和保存操作交由网络任务。
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        auto *got = static_cast<ip_event_got_ip_t *>(data);
        ip_address = got->ip_info.ip.addr;
        associated = true;
        has_ip = true;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        associated = true;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        associated = false;
        has_ip = false;
        disconnect_reason = static_cast<wifi_event_sta_disconnected_t *>(data)->reason;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        has_ip = false;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        scan_result = static_cast<wifi_event_sta_scan_done_t *>(data)->status;
        scan_done = true;
    }
}

esp_err_t configure(const LyricsWifiSettings &settings) {
    wifi_config_t config = {};
    memcpy(config.sta.ssid, settings.ssid, strlen(settings.ssid));
    memcpy(config.sta.password, settings.password, strlen(settings.password));
    esp_err_t ret = esp_wifi_remote_set_config(WIFI_IF_STA, &config);
    config = {};
    return ret;
}

bool supported(wifi_auth_mode_t mode) {
    return mode == WIFI_AUTH_OPEN || mode == WIFI_AUTH_WPA_PSK || mode == WIFI_AUTH_WPA2_PSK ||
        mode == WIFI_AUTH_WPA_WPA2_PSK || mode == WIFI_AUTH_WPA3_PSK || mode == WIFI_AUTH_WPA2_WPA3_PSK;
}

void collect_scan() {
    view.scanning = false;
    uint16_t count = 0;
    esp_err_t ret = esp_wifi_remote_scan_get_ap_num(&count);
    count = std::min<uint16_t>(count, 32);
    std::vector<wifi_ap_record_t> records(count);
    if (ret == ESP_OK && count) ret = esp_wifi_remote_scan_get_ap_records(&count, records.data());
    if (ret != ESP_OK) {
        view.message = "搜寻失败，请重试";
        ESP_LOGW(TAG, "读取扫描结果失败：%s", esp_err_to_name(ret));
        publish();
        return;
    }
    records.resize(count);
    std::sort(records.begin(), records.end(), [](const auto &a, const auto &b) { return a.rssi > b.rssi; });
    view.networks.clear();
    for (const auto &record : records) {
        const char *name = reinterpret_cast<const char *>(record.ssid);
        size_t size = strnlen(name, sizeof(record.ssid));
        if (!size || size > 32) continue;
        std::string ssid(name, size);
        auto duplicate = std::find_if(view.networks.begin(), view.networks.end(),
            [&](const auto &known) { return known.ssid == ssid; });
        if (duplicate == view.networks.end())
            view.networks.push_back({ssid, record.rssi, record.authmode != WIFI_AUTH_OPEN, supported(record.authmode)});
    }
    ++view.revision;
    view.message = view.networks.empty() ? "未发现附近网络，点击搜寻重试" : "搜寻完成，请选择要连接的网络";
    ESP_LOGI(TAG, "扫描完成，可选网络=%u", unsigned(view.networks.size()));
    publish();
}

void worker(void *arg) {
    auto queue = static_cast<QueueHandle_t>(arg);
    bool connect_enabled = settings_ready;
    active_settings = boot_settings;
    boot_settings = {};
    view.available = true;
    view.connecting = connect_enabled;
    view.message = connect_enabled ? "正在连接已保存的网络…" : "请选择设置，搜寻并连接 Wi-Fi";
    int64_t connection_deadline = connect_enabled ? esp_timer_get_time() + 25000000 : 0;
    int64_t retry_at = 0, scan_deadline = 0;
    publish();

    while (true) {
        Command command{};
        if (xQueueReceive(queue, &command, pdMS_TO_TICKS(150)) == pdTRUE) {
            if (command.kind == CommandKind::Scan) {
                if (!view.scanning && !view.connecting) {
                    wifi_scan_config_t config = {};
                    config.show_hidden = true;
                    config.scan_type = WIFI_SCAN_TYPE_ACTIVE;
                    scan_done = false;
                    esp_err_t ret = esp_wifi_remote_scan_start(&config, false);
                    view.scanning = ret == ESP_OK;
                    scan_deadline = esp_timer_get_time() + 20000000;
                    view.message = view.scanning ? "正在搜寻附近的 Wi-Fi…" : "当前无法扫描，请稍后重试";
                    if (ret != ESP_OK) ESP_LOGW(TAG, "发起扫描失败：%s", esp_err_to_name(ret));
                    publish();
                }
            } else if (!view.scanning && !view.connecting) {
                connect_enabled = false;
                esp_wifi_remote_disconnect();
                associated = false;
                has_ip = false;
                disconnect_reason = 0;
                view.connected = false;
                view.ip.clear();
                active_settings = command.credentials;
                esp_err_t ret = configure(active_settings);
                if (ret == ESP_OK) {
                    needs_save = true;
                    connect_enabled = true;
                    view.connecting = true;
                    view.message = "正在连接所选网络…";
                    connection_deadline = esp_timer_get_time() + 25000000;
                    retry_at = 0;
                } else {
                    active_settings = {};
                    view.message = "无法应用网络配置，请稍后重试";
                    ESP_LOGW(TAG, "应用 Wi-Fi 配置失败：%s", esp_err_to_name(ret));
                }
                publish();
            }
            command.credentials = {};
        }

        int64_t now = esp_timer_get_time();
        if (view.scanning && scan_done.exchange(false)) {
            if (scan_result == 0) collect_scan();
            else {
                view.scanning = false;
                view.message = "搜寻未完成，请重新搜寻";
                publish();
            }
        } else if (view.scanning && now > scan_deadline) {
            esp_wifi_remote_scan_stop();
            view.scanning = false;
            view.message = "搜寻超时，请重试";
            publish();
        }

        if (has_ip && !view.connected) {
            wifi_ap_record_t current = {};
            esp_err_t ret = esp_wifi_remote_sta_get_ap_info(&current);
            // 只有目标网络实际连接且得到地址后才覆盖已保存的凭据。
            if (ret == ESP_OK && !strncmp(reinterpret_cast<const char *>(current.ssid), active_settings.ssid, 32)) {
                esp_ip4_addr_t address;
                address.addr = ip_address.load();
                char ip[16];
                snprintf(ip, sizeof(ip), IPSTR, IP2STR(&address));
                view.ip = ip;
                view.ssid = active_settings.ssid;
                view.connected = true;
                view.connecting = false;
                connection_deadline = 0;
                view.message = "已连接：" + view.ssid + "  /  " + view.ip;
                if (needs_save) {
                    ret = save_network();
                    if (ret == ESP_OK) needs_save = false;
                    else {
                        view.message += "（保存失败，重启后使用原网络）";
                        ESP_LOGW(TAG, "保存网络失败：%s", esp_err_to_name(ret));
                    }
                }
                ESP_LOGI(TAG, "Wi-Fi 已获得地址：%s，WebSocket=ws://%s/ws", ip, ip);
                publish();
            }
        }
        if (!has_ip && view.connected) {
            view.connected = false;
            view.ip.clear();
            view.message = associated ? "正在重新获取网络地址…" : "网络已断开，正在重连…";
            publish();
        }

        int reason = disconnect_reason.exchange(0);
        bool authentication_failed = reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
            reason == WIFI_REASON_HANDSHAKE_TIMEOUT;
        bool no_ap = reason == WIFI_REASON_NO_AP_FOUND;
        if (view.connecting && (authentication_failed || no_ap || (connection_deadline && now > connection_deadline))) {
            connect_enabled = false;
            view.connecting = false;
            connection_deadline = 0;
            needs_save = false;
            active_settings = {};
            esp_wifi_remote_disconnect();
            associated = false;
            has_ip = false;
            view.message = authentication_failed ? "认证失败，请检查密码后重试；原保存网络已保留" :
                no_ap ? "找不到该网络，请重新搜寻；原保存网络已保留" : "连接超时，请检查网络和密码；原保存网络已保留";
            publish();
        }
        if (connect_enabled && !associated && !view.scanning && now >= retry_at) {
            esp_err_t ret = esp_wifi_remote_connect();
            retry_at = now + 5000000;
            if (ret != ESP_OK) ESP_LOGW(TAG, "连接暂未就绪：%s", esp_err_to_name(ret));
        }
    }
}
} // namespace

esp_err_t network_host_prepare() {
    gpio_config_t boot = {};
    boot.pin_bit_mask = 1ULL << 53;
    boot.mode = GPIO_MODE_OUTPUT;
    boot.pull_up_en = GPIO_PULLUP_ENABLE;
    esp_err_t ret = gpio_set_level(GPIO_NUM_53, 1);
    if (ret == ESP_OK) ret = gpio_config(&boot);
    if (ret != ESP_OK) return ret;
    ret = nvs_flash_init();
    if (ret != ESP_OK) return ret;
    settings_ready = load_saved();
    ret = esp_hosted_init();
    if (ret != ESP_OK) return ret;
    ret = esp_netif_init();
    if (ret != ESP_OK) return ret;
    ret = esp_event_loop_create_default();
    if (ret != ESP_OK) return ret;
    if (!esp_netif_create_default_wifi_sta()) return ESP_ERR_NO_MEM;
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_remote_init(&config);
    if (ret != ESP_OK) return ret;
    ret = esp_wifi_remote_set_storage(WIFI_STORAGE_RAM);
    if (ret != ESP_OK) return ret;
    ret = esp_wifi_remote_set_mode(WIFI_MODE_STA);
    driver_ready = ret == ESP_OK;
    return ret;
}

esp_err_t network_load_settings(const char *path) {
    if (settings_ready) return ESP_OK; // 触屏成功保存的网络优先于旧 SD 配置。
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
    settings_ready = lyrics_wifi_settings(root, boot_settings);
    needs_save = settings_ready;
    cJSON_Delete(root);
    memset(buffer, 0, sizeof(buffer));
    return settings_ready ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t network_start() {
    if (!driver_ready) {
        view.message = "C5 无线模块未就绪，请检查后重启";
        publish();
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t ret = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event, nullptr);
    if (ret != ESP_OK) return ret;
    ret = esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, event, nullptr);
    if (ret != ESP_OK) return ret;
    if (settings_ready && (ret = configure(boot_settings)) != ESP_OK) return ret;
    ret = esp_wifi_remote_start();
    if (ret != ESP_OK) return ret;
    QueueHandle_t queue = xQueueCreate(4, sizeof(Command));
    if (!queue) return ESP_ERR_NO_MEM;
    if (xTaskCreate(worker, "wifi_settings", 8192, queue, 3, nullptr) != pdPASS) {
        vQueueDelete(queue);
        return ESP_ERR_NO_MEM;
    }
    commands = queue;
    return ESP_OK;
}

bool network_request_scan() {
    QueueHandle_t queue = commands.load();
    if (!queue) return false;
    Command command{};
    command.kind = CommandKind::Scan;
    return xQueueSend(queue, &command, 0) == pdTRUE;
}

bool network_request_connect(const char *ssid, const char *password) {
    QueueHandle_t queue = commands.load();
    if (!queue) return false;
    Command command{};
    command.kind = CommandKind::Connect;
    if (!lyrics_wifi_credentials(ssid, password, command.credentials)) return false;
    bool sent = xQueueSend(queue, &command, 0) == pdTRUE;
    command.credentials = {};
    return sent;
}
