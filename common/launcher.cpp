#include "launcher.h"
#include "monochrome_theme.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "src/misc/lv_area_private.h"

namespace {
using namespace monochrome;
lv_obj_t *home;
lv_image_dsc_t background_image, frosted_strip;
constexpr int strip_y = 72, item_y = 46;
constexpr int radius = 34;

void draw_glass(lv_event_t *event) {
    auto *tile = lv_event_get_current_target_obj(event);
    auto *layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(tile, &bounds);
    if (frosted_strip.data) {
        // Keep the sampled wallpaper fixed in screen coordinates during a swipe.
        const lv_area_t saved = layer->_clip_area;
        lv_area_t clip;
        if (!lv_area_intersect(&clip, &saved, &bounds)) return;
        layer->_clip_area = clip;
        lv_draw_image_dsc_t image;
        lv_draw_image_dsc_init(&image);
        image.src = &frosted_strip;
        image.clip_radius = radius;
        image.image_area = bounds;
        lv_area_t band = {0, bounds.y1, wallpaper::width - 1, bounds.y2};
        lv_draw_image(layer, &image, &band);
        layer->_clip_area = saved;
    }
    lv_draw_rect_dsc_t rim;
    lv_draw_rect_dsc_init(&rim);
    rim.radius = radius;
    rim.bg_color = lv_color_white();
    rim.bg_opa = lv_obj_has_state(lv_obj_get_parent(tile), LV_STATE_PRESSED) ? 58 : 0;
    rim.border_width = 2;
    rim.border_color = lv_color_white();
    rim.border_opa = 96;
    lv_draw_rect(layer, &rim, &bounds);
    rim.border_side = LV_BORDER_SIDE_TOP;
    rim.border_opa = 135;
    rim.bg_opa = 0;
    lv_draw_rect(layer, &rim, &bounds);
    rim.border_side = LV_BORDER_SIDE_BOTTOM;
    rim.border_width = 1;
    rim.border_opa = 85;
    lv_draw_rect(layer, &rim, &bounds);
}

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

void launcher_set_wallpaper(const wallpaper::Frame *frame) {
    auto describe = [](lv_image_dsc_t &image, const void *data, int rows) {
        if (image.data) lv_image_cache_drop(&image);
        image.header.magic = LV_IMAGE_HEADER_MAGIC;
        image.header.cf = LV_COLOR_FORMAT_RGB565;
        image.header.w = wallpaper::width;
        image.header.h = rows;
        image.header.stride = wallpaper::width * 2;
        image.data_size = image.header.stride * rows;
        image.data = static_cast<const uint8_t *>(data);
    };
    describe(background_image, frame->pixels, wallpaper::height);
    describe(frosted_strip, frame->glass, wallpaper::tile_size);
    if (home) {
        lv_obj_set_style_bg_image_src(home, &background_image, 0);
        lv_obj_invalidate(home);
    }
}

void create_launcher(lv_obj_t *parent, const AppDefinition *apps, size_t count,
                     bool localized, const lv_font_t *body) {
    home = parent;
    if (background_image.data) lv_obj_set_style_bg_image_src(home, &background_image, 0);
    auto *launcher = lv_obj_create(parent);
    lv_obj_remove_style_all(launcher);
    lv_obj_set_pos(launcher, margin, strip_y);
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
        lv_obj_set_pos(item, int(i) * (cell + gap), item_y);
        lv_obj_set_size(item, cell, 222);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        if (app.available && !app.available()) {
            lv_obj_add_state(item, LV_STATE_DISABLED);
            lv_obj_set_style_opa(item, LV_OPA_40, LV_STATE_DISABLED);
        }
        lv_obj_add_event_cb(item, item_event, LV_EVENT_ALL, const_cast<AppDefinition *>(&app));
        auto *tile = card(item, 0, 0, wallpaper::tile_size, wallpaper::tile_size);
        lv_obj_set_style_radius(tile, radius, 0);
        lv_obj_set_style_bg_color(tile, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(tile, 45, 0);
        lv_obj_set_style_border_width(tile, 0, 0);
        lv_obj_set_style_shadow_color(tile, lv_color_hex(0x040828), 0);
        lv_obj_set_style_shadow_width(tile, 28, 0);
        lv_obj_set_style_shadow_offset_y(tile, 9, 0);
        lv_obj_set_style_shadow_opa(tile, 78, 0);
        lv_obj_align(tile, LV_ALIGN_TOP_MID, 0, wallpaper::tile_top - strip_y - item_y);
        lv_obj_add_event_cb(tile, draw_glass, LV_EVENT_DRAW_MAIN, nullptr);
        lv_obj_center(app_icon_create(tile, app.icon, 64, 0xFFFFFF));
        auto *name = text(item, localized ? app.name_cn : app.name_en, 0, 161, 1, body, 0xFFFFFF);
        lv_obj_set_width(name, lv_pct(100));
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    }
}
