#pragma once
#include "clock_style.h"
#include "esp_err.h"

ClockStyle clock_service_load_style();
esp_err_t clock_service_start(bool network_ready);
bool clock_service_save_style(ClockStyle style);
bool clock_service_time_ready();
