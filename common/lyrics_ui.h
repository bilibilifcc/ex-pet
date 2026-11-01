#pragma once
#include <lvgl.h>
#include <cJSON.h>
#include <cstddef>

// 调用者负责持有 LVGL 锁；字体数据在界面运行期间必须保持有效。
bool lyrics_ui_create(const void *regular, size_t regular_size, const void *medium, size_t medium_size);
void lyrics_ui_apply(const cJSON *state, bool timeline);
void lyrics_ui_disconnect();
void lyrics_ui_set_active(bool active);
const lv_font_t *lyrics_ui_small_font();
const lv_font_t *lyrics_ui_body_font();
const lv_font_t *lyrics_ui_title_font();
const lv_font_t *lyrics_ui_lyric_font();
#ifdef LYRICS_ALBUM_COVER
// 图像由仿真主线程持有；替换前先调用本接口，之后才可释放旧数据。
void lyrics_ui_set_artwork(const lv_image_dsc_t *cover, const lv_image_dsc_t *background,
                           uint32_t accent = 0xACF1CA, uint32_t dominant = 0x25473F);
#endif
