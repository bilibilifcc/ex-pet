#pragma once
#include <string>

// 用户提供3500mAh、最大充电电流1A；仅允许明确列出的硬件档位。
inline constexpr int battery_charge_steps[] = {100, 125, 150, 175, 200, 300, 400, 500, 600, 700, 800, 900, 1000};
struct BatteryState {
    bool available = false, present = false, usb_power = false;
    bool charging = false, charged = false, discharging = false;
    bool thermal_limited = false, input_limited = false, applying = false;
    int percent = -1, millivolts = 0;
    int charge_stage = -1;
    int charge_milliamps = -1; // 0x62恒流设定，绝非实际电流测量。
    int input_limit_milliamps = -1;
    std::string message;
};
struct BatteryActions {
    bool (*snapshot)(BatteryState &) = nullptr;
    bool (*configure)(int milliamps) = nullptr;
};
