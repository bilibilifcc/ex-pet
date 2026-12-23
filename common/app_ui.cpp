#include "launcher.h"
#include "monochrome_theme.h"
#include "app_ui.h"
#include "app_manager.h"
#include "app_icons.h"
#include "apps/app_registry.h"
#include "apps/settings_app.h"
#include "lyrics_ui.h"
#include <algorithm>
#include <cstdio>

namespace {
using namespace monochrome;
lv_obj_t *home, *wifi_icon, *battery_fill, *battery_caption, *battery_charge;
const lv_font_t *small, *body;
bool localized;

}

void app_ui_create(lv_obj_t *lyrics_screen, bool lyrics_ready, AppWifiActions actions,
                   const ClockUiConfig &clock, bool (*storage_ready)(), DisplayPowerActions display, BatteryActions battery_actions, SystemPowerActions power_actions, AudioVolumeActions volume) {
    lyrics_ui_set_active(false);
    localized = lyrics_ui_small_font() != nullptr;
    small = localized ? lyrics_ui_small_font() : LV_FONT_DEFAULT;
    body = localized ? lyrics_ui_body_font() : LV_FONT_DEFAULT;
    home = monochrome::screen(small);
    auto *status = lv_obj_create(home);
    lv_obj_remove_style_all(status);
    lv_obj_set_size(status, LV_SIZE_CONTENT, 44);
    lv_obj_set_style_pad_hor(status, 16, 0);
    lv_obj_set_style_radius(status, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(status, lv_color_hex(0x08112A), 0);
    lv_obj_set_style_bg_opa(status, 92, 0);
    lv_obj_set_style_border_width(status, 1, 0);
    lv_obj_set_style_border_color(status, lv_color_white(), 0);
    lv_obj_set_style_border_opa(status, 55, 0);
    lv_obj_set_flex_flow(status, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status, 10, 0);
    lv_obj_remove_flag(status, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(status, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(status, LV_ALIGN_TOP_RIGHT, -30, 22);
    wifi_icon = app_icon_create(status, AppIcon::WifiOff, 24, 0xC4CEE0);
    battery_caption = text(status, "--%", 0, 0, 66, small);
    lv_obj_set_style_text_align(battery_caption, LV_TEXT_ALIGN_RIGHT, 0);
    auto *battery = lv_obj_create(status);
    lv_obj_remove_style_all(battery);
    lv_obj_set_size(battery, 44, 24);
    lv_obj_remove_flag(battery, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(battery, LV_OBJ_FLAG_SCROLLABLE);
    auto *shell = card(battery, 0, 1, 39, 22);
    lv_obj_set_style_radius(shell, 5, 0);
    lv_obj_set_style_bg_opa(shell, 0, 0);
    lv_obj_set_style_border_color(shell, lv_color_hex(foreground), 0);
    auto *terminal = card(battery, 41, 7, 3, 10);
    lv_obj_set_style_radius(terminal, 1, 0);
    lv_obj_set_style_bg_color(terminal, lv_color_hex(foreground), 0);
    lv_obj_set_style_border_width(terminal, 0, 0);
    battery_fill = card(shell, 3, 3, 31, 14);
    lv_obj_set_style_radius(battery_fill, 2, 0);
    lv_obj_set_style_border_width(battery_fill, 0, 0);
    lv_obj_set_style_bg_color(battery_fill, lv_color_hex(foreground), 0);
    lv_obj_add_flag(battery_fill, LV_OBJ_FLAG_HIDDEN);
    battery_charge = app_icon_create(shell, AppIcon::Charge, 12);
    // 为充电标记保留深色底，避免部分电量填充时白色闪电与白色容量重叠。
    lv_obj_set_style_bg_color(battery_charge, lv_color_hex(background), 0);
    lv_obj_set_style_bg_opa(battery_charge, LV_OPA_COVER, 0);
    lv_obj_center(battery_charge);
    lv_obj_add_flag(battery_charge, LV_OBJ_FLAG_HIDDEN);

    app_registry_configure({lyrics_screen, lyrics_ready, actions, clock, storage_ready, display, battery_actions, power_actions, volume});
    size_t count = 0;
    const auto *definitions = app_registry(count);
    if (!app_manager_init(home, definitions, count)) return;
    create_launcher(home, definitions, count, localized, body);
    lv_obj_add_flag(lyrics_screen, LV_OBJ_FLAG_CLICKABLE);
    app_manager_home();
}

void app_ui_update_wifi(const AppWifiState &state) {
    settings_app_update_wifi(state);
    if (!wifi_icon) return;
    app_icon_set(wifi_icon, state.connected || state.connecting ? AppIcon::Wifi : AppIcon::WifiOff, 24);
    lv_obj_set_style_image_recolor(wifi_icon, lv_color_hex(state.connected ? 0xFFFFFF : 0xC4CEE0), 0);
    lv_obj_set_style_image_opa(wifi_icon, state.connecting ? LV_OPA_50 : LV_OPA_COVER, 0);
}

void app_ui_update_battery(const BatteryState &state) {
    if (!battery_caption) return;
    char caption[16];
    const bool known = state.available && state.present && state.percent >= 0;
    const int percent = std::clamp(state.percent, 0, 100);
    if (known) snprintf(caption, sizeof(caption), "%d%%", percent);
    else snprintf(caption, sizeof(caption), "--%%");
    lv_label_set_text(battery_caption, caption);
    if (known && percent > 0) {
        lv_obj_set_width(battery_fill, std::max(1, (31 * percent + 99) / 100));
        lv_obj_remove_flag(battery_fill, LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(battery_fill, LV_OBJ_FLAG_HIDDEN);
    if (state.available && state.present && state.charging) {
        lv_obj_remove_flag(battery_charge, LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(battery_charge, LV_OBJ_FLAG_HIDDEN);
}

void app_ui_clock_style_saved(ClockStyle style, bool success) {
    settings_app_clock_style_saved(style, success);
}
