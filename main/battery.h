#pragma once
#include "esp_err.h"
#include "battery_state.h"

// 在触摸总线和应用界面创建后调用；采样在独立任务中执行。
esp_err_t battery_start();
bool battery_snapshot(BatteryState &state);
bool battery_configure(int milliamps);
// Explicit user-requested PMIC software power-off; no supply rail reconfiguration.
esp_err_t battery_power_off();
