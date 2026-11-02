#include "pet_ui.h"
#include "app_theme.h"
#include "lyrics_ui.h"
namespace {
lv_obj_t *screen, *character, *caption;
const lv_image_dsc_t *sprites;
unsigned current_emotion;
bool has_message;
}
void pet_ui_set_images(const lv_image_dsc_t *images) {
    sprites = images;
    if (character && sprites) lv_image_set_src(character, &sprites[current_emotion]);
    if (caption && sprites && !has_message) lv_label_set_text(caption, "我在这里，等你说话。");
}
lv_obj_t *pet_ui_create() {
    if (screen) return screen;
    const auto *font = lyrics_ui_body_font() ? lyrics_ui_body_font() : LV_FONT_DEFAULT;
    screen = app_theme::screen(font);
    int w = lv_display_get_horizontal_resolution(nullptr), h = lv_display_get_vertical_resolution(nullptr);
    character = lv_image_create(screen);
    lv_obj_align(character, LV_ALIGN_CENTER, -w / 5, 0);
    if (sprites) lv_image_set_src(character, &sprites[current_emotion]);
    auto *panel = app_theme::card(screen, w / 2, h / 4, w / 2 - 40, h / 2);
    app_theme::text(panel, "月社妃", 24, 24, w / 2 - 90, font, app_theme::accent);
    caption = app_theme::text(panel, sprites ? "我在这里，等你说话。" : "请复制桌宠资源到 SD 卡后重启。", 24, 82, w / 2 - 90, font);
    lv_obj_set_height(caption, h / 2 - 100);
    lv_label_set_long_mode(caption, LV_LABEL_LONG_SCROLL_CIRCULAR);
    return screen;
}
void pet_ui_apply(const char *text, unsigned emotion) {
    has_message = true;
    current_emotion = emotion < 7 ? emotion : 0;
    pet_ui_create();
    lv_label_set_text(caption, text);
    if (sprites) lv_image_set_src(character, &sprites[current_emotion]);
}
