#pragma once
#include <lvgl.h>
#include "battery_state.h"
#include "clock_ui.h"
#include "music_state.h"
#include <cstdint>
#include <string>
#include <vector>

struct AppWifiNetwork {
    std::string ssid;
    int rssi = -100;
    bool secured = true;
    bool supported = true;
};

struct AppWifiState {
    bool available = false;
    bool scanning = false;
    bool connecting = false;
    bool connected = false;
    uint32_t revision = 0;
    std::string ssid, ip, message;
    std::vector<AppWifiNetwork> networks;
};

struct AppWifiActions {
    bool (*scan)() = nullptr;
    bool (*connect)(const char *ssid, const char *password) = nullptr;
};

// 调用方持有 LVGL 锁；网络动作回调只能入队，不能阻塞显示任务。
void app_ui_create(lv_obj_t *lyrics_screen, bool lyrics_ready, AppWifiActions actions, const ClockUiConfig &clock, MusicActions music = {});
void app_ui_update_wifi(const AppWifiState &state);
void app_ui_update_battery(const BatteryState &state);
void app_ui_clock_style_saved(ClockStyle style, bool success);
