#include "launcher.h"
#include "monochrome_theme.h"
#include <algorithm>

namespace {
using namespace monochrome;
constexpr int page_width = 1280;
constexpr int per_page = 2;
void open_application(lv_event_t *event) {
    const auto *app = static_cast<const AppDefinition *>(lv_event_get_user_data(event));
    app_manager_open(app->id);
}

void update_indicator(lv_event_t *event) {
    auto *launcher = lv_event_get_target_obj(event);
    auto *marker = static_cast<lv_obj_t *>(lv_event_get_user_data(event));
    int last = int(lv_obj_get_child_count(launcher)) - 1;
    if (last < 1) return;
    const int scroll = std::clamp<int>(lv_obj_get_scroll_x(launcher), 0, page_width * last);
    lv_obj_set_x(marker, scroll * 44 / page_width);
}
} // namespace

void create_launcher(lv_obj_t *parent, const AppDefinition *apps, size_t count,
                     bool localized, const lv_font_t *title, const lv_font_t *small_font) {
    auto *launcher = lv_obj_create(parent);
    lv_obj_remove_style_all(launcher);
    lv_obj_set_size(launcher, page_width, 372);
    lv_obj_set_y(launcher, 72);
    lv_obj_set_scroll_dir(launcher, LV_DIR_HOR);
    lv_obj_set_scroll_snap_x(launcher, LV_SCROLL_SNAP_START);
    lv_obj_set_scrollbar_mode(launcher, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(launcher, LV_OBJ_FLAG_SCROLL_ONE);
    lv_obj_remove_flag(launcher, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_t *page = nullptr;
    for (size_t i = 0; i < count; ++i) {
        if (i % per_page == 0) {
            page = lv_obj_create(launcher);
            lv_obj_remove_style_all(page);
            lv_obj_set_pos(page, (i / per_page) * page_width, 0);
            lv_obj_set_size(page, page_width, 338);
            lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_flag(page, LV_OBJ_FLAG_SNAPPABLE);
        }
        const auto &app = apps[i];
        auto *item = card(page, 36 + (i % per_page) * 616, 12, 592, 292);
        lv_obj_set_style_radius(item, 32, 0);
        lv_obj_set_style_bg_color(item, lv_color_hex(selected), LV_STATE_PRESSED);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        if (app.available && !app.available()) {
            lv_obj_add_state(item, LV_STATE_DISABLED);
            lv_obj_set_style_opa(item, LV_OPA_40, LV_STATE_DISABLED);
        }
        lv_obj_add_event_cb(item, open_application, LV_EVENT_CLICKED, const_cast<AppDefinition *>(&app));
        auto *tile = card(item, 48, 86, 118, 118);
        lv_obj_set_style_bg_color(tile, lv_color_hex(control), 0);
        lv_obj_set_style_radius(tile, 32, 0);
        lv_obj_center(app_icon_create(tile, app.icon, 64));
        text(item, localized ? app.name_cn : app.name_en, 206, 88, 370, title);
        text(item, localized ? app.description_cn : app.description_en, 208, 162, 365, small_font, muted);
    }
    const int pages = (count + per_page - 1) / per_page;
    if (pages <= 1) return;
    auto *rail = card(parent, (page_width - pages * 44) / 2, 407, pages * 44, 8);
    lv_obj_set_style_border_width(rail, 0, 0);
    lv_obj_set_style_bg_color(rail, lv_color_hex(border), 0);
    auto *marker = card(rail, 0, 0, 44, 8);
    lv_obj_set_style_border_width(marker, 0, 0);
    lv_obj_set_style_bg_color(marker, lv_color_hex(accent), 0);
    lv_obj_add_event_cb(launcher, update_indicator, LV_EVENT_SCROLL, marker);
}
