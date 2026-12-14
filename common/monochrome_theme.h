#pragma once
#include "app_theme.h"

#include "device_palette.h"

namespace monochrome {
using device_palette::background;
using device_palette::panel;
using device_palette::accent;
using device_palette::foreground;
using device_palette::muted;
using device_palette::border;
using device_palette::control;
using device_palette::selected;

inline lv_obj_t *text(lv_obj_t *parent, const char *value, int x, int y, int width,
                      const lv_font_t *font, uint32_t color = foreground) {
    return app_theme::text(parent, value, x, y, width, font, color);
}
inline lv_obj_t *screen(const lv_font_t *font) {
    auto *obj = app_theme::screen(font);
    lv_obj_set_style_bg_color(obj, lv_color_hex(background), 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(foreground), 0);
    return obj;
}
inline lv_obj_t *card(lv_obj_t *parent, int x, int y, int width, int height) {
    auto *obj = app_theme::card(parent, x, y, width, height);
    lv_obj_set_style_bg_color(obj, lv_color_hex(panel), 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(border), 0);
    return obj;
}
inline void scrollbar(lv_obj_t *obj) {
    lv_obj_set_style_bg_color(obj, lv_color_hex(0x737373), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(obj, LV_OPA_60, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(obj, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(obj, 2, LV_PART_SCROLLBAR);
}
} // namespace monochrome
