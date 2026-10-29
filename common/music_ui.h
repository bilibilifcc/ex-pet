#pragma once
#include "music_state.h"
#include <lvgl.h>
void music_ui_create(MusicActions actions);
lv_obj_t *music_ui_screen();
void music_ui_enter();
void music_ui_leave();

struct MusicUiTiming { uint32_t spectrum_tick_ms, spectrum_max_gap_ms; };
MusicUiTiming music_ui_timing(); // 原子读取；不要求 LVGL 锁，仅用于诊断
