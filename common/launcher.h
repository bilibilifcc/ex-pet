#pragma once
#include "app_manager.h"

void create_launcher(lv_obj_t *parent, const AppDefinition *apps, size_t count,
                     bool localized, const lv_font_t *title, const lv_font_t *small_font);
