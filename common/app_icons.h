#pragma once
#include <lvgl.h>

enum class AppIcon { Settings, Lyrics, Music, Clock, Wifi, WifiOff, Usb, Charge, Battery, Pet, Timing };
// IconPark outline SVG 构建为 A8 掩码；尺寸为24、28、64（Charge为12）。
const lv_image_dsc_t *app_icon_source(AppIcon icon, unsigned size);
lv_obj_t *app_icon_create(lv_obj_t *parent, AppIcon icon, unsigned size,
                          uint32_t color = 0xF2F2F2);
void app_icon_set(lv_obj_t *image, AppIcon icon, unsigned size);
