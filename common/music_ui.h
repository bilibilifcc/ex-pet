#pragma once
#include "music_state.h"
#include <lvgl.h>
void music_ui_create(MusicActions actions);
lv_obj_t *music_ui_screen();
void music_ui_open();
