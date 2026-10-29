#pragma once
#include "app_services.h"
lv_obj_t *settings_app_create(const AppServices &services);
void settings_app_enter();
void settings_app_leave();
void settings_app_update_wifi(const AppWifiState &state);
void settings_app_clock_style_saved(ClockStyle style, bool success);
