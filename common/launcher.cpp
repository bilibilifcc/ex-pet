#include "launcher.h"
#include "monochrome_theme.h"

namespace {
using namespace monochrome;
constexpr int visible_icons = 4;
constexpr int margin = 36, gap = 24;
constexpr int viewport = 1280 - margin * 2;
constexpr int cell = (viewport - gap * (visible_icons - 1)) / visible_icons;
// With no overflow LVGL cannot start scrolling, so suppress a drag that would
// otherwise become a click on the same icon, also at either end of the strip.
lv_obj_t *pressed_item;
lv_point_t origin;
void item_event(lv_event_t *event) {
    auto *item = lv_event_get_current_target_obj(event);
    auto code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESS_LOST) {
        if (pressed_item == item) pressed_item = nullptr;
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_CLICKED) return;
    auto *input = lv_event_get_indev(event);
    if (!input) return;
    lv_point_t point;
    lv_indev_get_point(input, &point);
    if (code == LV_EVENT_PRESSED) {
        origin = point;
        pressed_item = item;
        return;
    }
    if (pressed_item != item) return;
    const int dx = point.x - origin.x, dy = point.y - origin.y;
    if (dx * dx + dy * dy > 18 * 18) {
        pressed_item = nullptr;
        return;
    }
    if (code == LV_EVENT_CLICKED) {
        pressed_item = nullptr;
        const auto *app = static_cast<const AppDefinition *>(lv_event_get_user_data(event));
        app_manager_open(app->id);
    }
}
} // namespace

void create_launcher(lv_obj_t *parent, const AppDefinition *apps, size_t count,
                     bool localized, const lv_font_t *body) {
    auto *launcher = lv_obj_create(parent);
    lv_obj_remove_style_all(launcher);
    lv_obj_set_pos(launcher, margin, 72);
    lv_obj_set_size(launcher, viewport, 338);
    lv_obj_set_scroll_dir(launcher, LV_DIR_HOR);
    lv_obj_set_scroll_snap_x(launcher, LV_SCROLL_SNAP_NONE);
    lv_obj_set_scrollbar_mode(launcher, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(launcher, LV_OBJ_FLAG_SCROLL_ELASTIC);
    // One continuous strip. The fifth item extends the content by one column.
    for (size_t i = 0; i < count; ++i) {
        const auto &app = apps[i];
        auto *item = lv_obj_create(launcher);
        lv_obj_remove_style_all(item);
        lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(item, int(i) * (cell + gap), 65);
        lv_obj_set_size(item, cell, 200);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        if (app.available && !app.available()) {
            lv_obj_add_state(item, LV_STATE_DISABLED);
            lv_obj_set_style_opa(item, LV_OPA_40, LV_STATE_DISABLED);
        }
        lv_obj_add_event_cb(item, item_event, LV_EVENT_ALL, const_cast<AppDefinition *>(&app));
        auto *tile = card(item, 0, 0, 104, 104);
        lv_obj_set_style_radius(tile, 26, 0);
        lv_obj_align(tile, LV_ALIGN_TOP_MID, 0, 14);
        lv_obj_center(app_icon_create(tile, app.icon, 64));
        auto *name = text(item, localized ? app.name_cn : app.name_en, 0, 136, 1, body);
        lv_obj_set_width(name, lv_pct(100));
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    }
}
