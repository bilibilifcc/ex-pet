#pragma once
#include "app_theme.h"

// 首页、设置和实时歌词使用的灰阶主题；音乐和时钟继续使用 app_theme。
namespace monochrome {
constexpr uint32_t background = 0x090909, panel = 0x181818, accent = 0xF2F2F2;
constexpr uint32_t foreground = 0xEAEAEA, muted = 0x909090, border = 0x333333;
constexpr uint32_t control = 0x272727, selected = 0x353535;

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
