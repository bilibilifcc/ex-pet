#pragma once
#include "display_power_state.h"
#include "driver/gpio.h"
#include "esp_err.h"

// 在LVGL首页和触摸设备创建后启动。visibility在持有LVGL锁时调用。
esp_err_t display_power_start(gpio_num_t backlight, void (*visibility)(bool));
bool display_power_snapshot(DisplayPowerState &state);
bool display_power_configure(const DisplayPowerSettings &settings);
