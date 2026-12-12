#pragma once
#include <cstdint>
#include <string>

struct DisplayPowerSettings {
    uint32_t brightness = 100; // 10..100，避免手动调到无法操作。
    uint32_t dim_seconds = 60; // 0为关闭；默认一分钟降至5%。
    uint32_t off_seconds = 0;  // 默认不熄背光，适合桌搭。
    uint32_t awake_on_usb = 0;
};
struct DisplayPowerState {
    DisplayPowerSettings settings;
    bool ready = false, saved = true, dimmed = false, screen_off = false;
    std::string message;
};
struct DisplayPowerActions {
    bool (*snapshot)(DisplayPowerState &) = nullptr;
    bool (*configure)(const DisplayPowerSettings &) = nullptr;
};
