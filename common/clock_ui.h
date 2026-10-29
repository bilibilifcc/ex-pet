#pragma once
#include "clock_style.h"
#include "nixie_assets.h"
#include <lvgl.h>
#include <cstddef>

struct ClockUiConfig {
    ClockStyle initial = ClockStyle::Minimal;
    bool (*save_style)(ClockStyle) = nullptr;
    bool (*time_ready)() = nullptr;
    const void *font_data = nullptr;
    size_t font_size = 0;
    const NixieAssets *nixie = nullptr;
    uint32_t (*random_value)() = nullptr;
};

struct ClockStyleInfo {
    ClockStyle id;
    const char *name_cn, *name_en, *description_cn, *description_en;
};
size_t clock_ui_style_count();
const ClockStyleInfo &clock_ui_style_info(size_t index);
// 均由调用方持有 LVGL 锁。时钟风格只负责构建与渲染，不访问网络或 NVS。
void clock_ui_create(const ClockUiConfig &config);
void clock_ui_set_style(ClockStyle style);
void clock_ui_enter();
void clock_ui_leave();
lv_obj_t *clock_ui_screen();
