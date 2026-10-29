#pragma once
#include "app_manager.h"
#include "app_services.h"
void app_registry_configure(const AppServices &services);
const AppDefinition *app_registry(size_t &count);
void app_registry_set_clock_style(ClockStyle style);
