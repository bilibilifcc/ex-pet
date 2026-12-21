#pragma once
#include "display_power_state.h"
#include "driver/gpio.h"
#include "esp_err.h"

// 在LVGL首页和触摸设备创建后启动。visibility在持有LVGL锁时调用。
esp_err_t display_power_start(gpio_num_t backlight, void (*visibility)(bool));
// Temporary override for running timers. Does not change the saved timeouts.
void display_power_timing_active(bool active);
bool display_power_snapshot(DisplayPowerState &state);
bool display_power_configure(const DisplayPowerSettings &settings);
