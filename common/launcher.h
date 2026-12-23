#pragma once
#include "app_manager.h"
#include "wallpaper.h"

// Keep the frame alive until the next call. Caller holds the LVGL lock.
void launcher_set_wallpaper(const wallpaper::Frame *frame);

void create_launcher(lv_obj_t *parent, const AppDefinition *apps, size_t count,
                     bool localized, const lv_font_t *body);
