#pragma once
#include <lvgl.h>
#include <cJSON.h>
#include <cstddef>

// 调用者负责持有 LVGL 锁；字体数据在界面运行期间必须保持有效。
bool lyrics_ui_create(const void *regular, size_t regular_size, const void *medium, size_t medium_size);
void lyrics_ui_apply(const cJSON *state, bool timeline);
void lyrics_ui_disconnect();
