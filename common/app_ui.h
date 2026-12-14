#pragma once
#include <lvgl.h>
#include "battery_state.h"
#include "app_services.h"

// 调用方持有 LVGL 锁；网络动作回调只能入队，不能阻塞显示任务。
void app_ui_create(lv_obj_t *lyrics_screen, bool lyrics_ready, AppWifiActions actions, const ClockUiConfig &clock, bool (*storage_ready)() = {}, DisplayPowerActions display = {}, BatteryActions battery = {}, SystemPowerActions power = {}, AudioVolumeActions volume = {});
void app_ui_update_wifi(const AppWifiState &state);
void app_ui_update_battery(const BatteryState &state);
void app_ui_clock_style_saved(ClockStyle style, bool success);
