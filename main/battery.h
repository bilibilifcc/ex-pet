#pragma once
#include "esp_err.h"

// 在触摸总线和应用界面创建后调用；采样在独立任务中执行。
esp_err_t battery_start();
