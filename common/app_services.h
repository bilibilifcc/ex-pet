#pragma once
#include "clock_ui.h"
#include "audio_volume.h"
#include "display_power_state.h"
#include "battery_state.h"
#include "system_power_state.h"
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
    bool available = false, scanning = false, connecting = false, connected = false;
    uint32_t revision = 0;
    std::string ssid, ip, message;
    std::vector<AppWifiNetwork> networks;
};
struct AppWifiActions {
    bool (*scan)() = nullptr;
    bool (*connect)(const char *ssid, const char *password) = nullptr;
};

// 后台服务通过非阻塞命令与快照接入 UI，不依赖具体页面。
struct AppServices {
    lv_obj_t *lyrics_screen = nullptr;
    bool lyrics_ready = false;
    AppWifiActions wifi;
    ClockUiConfig clock;
    bool (*storage_ready)() = nullptr;
    DisplayPowerActions display;
    BatteryActions battery;
    SystemPowerActions power;
    AudioVolumeActions volume;
};
