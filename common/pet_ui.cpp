#include "pet_ui.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include <string>
#include "monochrome_theme.h"
#include "lyrics_ui.h"
namespace {
lv_obj_t *screen, *character, *caption_area, *caption;
const lv_image_dsc_t *sprites;
unsigned current_emotion;
lv_obj_t *name_label;
std::string pet_name = "月社妃";
}
void pet_ui_set_images(const lv_image_dsc_t *images, const char *name) {
    auto *previous = sprites;
    sprites = images;
    pet_name = name;
    current_emotion = 0;
    if (character) lv_image_set_src(character, sprites);
    if (previous) for (int i = 0; i < 7; ++i) lv_image_cache_drop(previous + i);
    if (name_label) lv_label_set_text(name_label, pet_name.c_str());
    if (caption) {
        lv_obj_scroll_to_y(caption_area, 0, LV_ANIM_OFF);
        lv_label_set_text(caption, "我在这里，等你说话。");
    }
}
lv_obj_t *pet_ui_create() {
    if (screen) return screen;
    const auto *font = lyrics_ui_body_font() ? lyrics_ui_body_font() : LV_FONT_DEFAULT;
    screen = monochrome::screen(font);
    int w = lv_display_get_horizontal_resolution(nullptr), h = lv_display_get_vertical_resolution(nullptr);
    character = lv_image_create(screen);
    lv_obj_align(character, LV_ALIGN_CENTER, -w / 5, 0);
    if (sprites) lv_image_set_src(character, &sprites[current_emotion]);
    auto *panel = monochrome::card(screen, w / 2, h / 4, w / 2 - 40, h / 2);
    name_label = monochrome::text(panel, pet_name.c_str(), 24, 24, w / 2 - 90, font, monochrome::accent);
    caption_area = lv_obj_create(panel);
    lv_obj_remove_style_all(caption_area);
    lv_obj_set_pos(caption_area, 24, 82);
    lv_obj_set_size(caption_area, w / 2 - 90, h / 2 - 100);
    lv_obj_set_scroll_dir(caption_area, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(caption_area, LV_SCROLLBAR_MODE_AUTO);
    monochrome::scrollbar(caption_area);

    caption = monochrome::text(caption_area, sprites ? "我在这里，等你说话。" : "请复制桌宠资源到 SD 卡后重启。",
                              0, 0, w / 2 - 100, font);
    lv_label_set_long_mode(caption, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(caption, LV_SIZE_CONTENT);
    lv_obj_set_style_text_line_space(caption, 5, 0);
    return screen;
}
void pet_ui_apply(const char *text, unsigned emotion) {
    current_emotion = emotion < 7 ? emotion : 0;
    pet_ui_create();
    lv_obj_scroll_to_y(caption_area, 0, LV_ANIM_OFF);
    lv_label_set_text(caption, text);
    if (sprites) lv_image_set_src(character, &sprites[current_emotion]);
}
