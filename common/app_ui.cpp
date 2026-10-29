#include "app_theme.h"
#include "app_ui.h"
#include "app_manager.h"
#include "apps/app_registry.h"
#include "apps/settings_app.h"
#include "lyrics_ui.h"
#include <cstdio>

namespace {
using namespace app_theme;
lv_obj_t *home, *home_status, *battery_fill, *battery_caption;
const lv_font_t *small, *title;
bool localized;
const char *tr(const char *cn, const char *en) { return localized ? cn : en; }
void open_application(lv_event_t *event) {
    const auto *definition = static_cast<const AppDefinition *>(lv_event_get_user_data(event));
    app_manager_open(definition->id);
}
} // namespace

void app_ui_create(lv_obj_t *lyrics_screen, bool lyrics_ready, AppWifiActions actions,
                   const ClockUiConfig &clock, MusicActions music) {
    localized = lyrics_ui_small_font() != nullptr;
    small = localized ? lyrics_ui_small_font() : LV_FONT_DEFAULT;
    title = localized ? lyrics_ui_title_font() : LV_FONT_DEFAULT;
    home = app_theme::screen(small);
    text(home, "Tick", 40, 24, 450, title);
    text(home, tr("应用", "Applications"), 42, 77, 500, small, muted);
    home_status = text(home, tr("无线服务初始化中…", "Initializing Wi-Fi..."), 650, 79, 590, small, muted);
    lv_obj_set_style_text_align(home_status, LV_TEXT_ALIGN_RIGHT, 0);
    auto *battery_icon = card(home, 960, 35, 44, 24);
    lv_obj_set_style_radius(battery_icon, 5, 0);
    lv_obj_set_style_border_color(battery_icon, lv_color_hex(muted), 0);
    auto *terminal = card(home, 1005, 42, 4, 10);
    lv_obj_set_style_radius(terminal, 1, 0);
    lv_obj_set_style_bg_color(terminal, lv_color_hex(muted), 0);
    battery_fill = card(battery_icon, 3, 3, 36, 16);
    lv_obj_set_style_radius(battery_fill, 2, 0);
    lv_obj_set_style_border_width(battery_fill, 0, 0);
    lv_obj_add_flag(battery_fill, LV_OBJ_FLAG_HIDDEN);
    battery_caption = text(home, tr("电量 --", "Battery --"), 1022, 35, 218, small, muted);
    lv_obj_set_style_text_align(battery_caption, LV_TEXT_ALIGN_RIGHT, 0);

    app_registry_configure({lyrics_screen, lyrics_ready, actions, clock, music});
    size_t count = 0;
    const auto *definitions = app_registry(count);
    LV_ASSERT(app_manager_init(home, definitions, count));

    // 一行四卡；更多应用横向滑动，不挤压现有布局。
    auto *launcher = lv_obj_create(home);
    lv_obj_remove_style_all(launcher);
    lv_obj_set_pos(launcher, 40, 128);
    lv_obj_set_size(launcher, 1200, 280);
    lv_obj_set_scroll_dir(launcher, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(launcher, LV_SCROLLBAR_MODE_AUTO);
    for (size_t i = 0; i < count; ++i) {
        const auto &app = definitions[i];
        bool available = !app.available || app.available();
        auto *item = card(launcher, int(i) * 306, 0, 282, 256);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        if (!available) lv_obj_add_state(item, LV_STATE_DISABLED);
        lv_obj_add_event_cb(item, open_application, LV_EVENT_CLICKED, const_cast<AppDefinition *>(&app));
        auto *icon_box = card(item, 28, 28, 72, 72);
        lv_obj_set_style_bg_color(icon_box, lv_color_hex(0x29433F), 0);
        auto *icon = text(icon_box, localized ? app.icon_cn : app.icon_en, 0, 0, 70, title, accent);
        lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(icon);
        text(item, localized ? app.name_cn : app.name_en, 28, 124, 226, title);
        text(item, available ? (localized ? app.description_cn : app.description_en) :
            tr("请复制字体后重启", "Copy fonts and restart"), 30, 188, 224, small, muted);
    }
    lv_obj_add_flag(lyrics_screen, LV_OBJ_FLAG_CLICKABLE);
    app_manager_home();
}

void app_ui_update_wifi(const AppWifiState &state) {
    settings_app_update_wifi(state);
    if (!home_status) return;
    std::string summary = state.connected ? "Wi-Fi  /  " + state.ip :
        state.connecting ? tr("Wi-Fi 连接中…", "Connecting to Wi-Fi...") : tr("Wi-Fi 未连接", "Wi-Fi disconnected");
    lv_label_set_text(home_status, summary.c_str());
}

void app_ui_update_battery(const BatteryState &state) {
    if (!battery_caption) return;
    char caption[96];
    uint32_t color = muted;
    if (!state.available) snprintf(caption, sizeof(caption), "%s", tr("电量不可用", "Battery unavailable"));
    else if (!state.present) snprintf(caption, sizeof(caption), "%s", state.usb_power ?
        tr("外接电源 / 无电池", "USB / No battery") : tr("未检测到电池", "No battery"));
    else {
        const char *status = state.charging ? tr("充电中", "Charging") : state.charged ?
            tr("已充满", "Charged") : state.usb_power ? tr("外接电源", "USB") : "";
        if (state.percent >= 0) snprintf(caption, sizeof(caption), "%d%%  %s", state.percent, status);
        else snprintf(caption, sizeof(caption), "--%%  %s", status);
        color = state.percent >= 0 && state.percent <= 20 && !state.charging ? 0xE4BC7A : accent;
    }
    lv_label_set_text(battery_caption, caption);
    lv_obj_set_style_text_color(battery_caption, lv_color_hex(color), 0);
    if (state.available && state.present && state.percent > 0) {
        lv_obj_set_width(battery_fill, (36 * state.percent + 99) / 100);
        lv_obj_set_style_bg_color(battery_fill, lv_color_hex(color), 0);
        lv_obj_remove_flag(battery_fill, LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(battery_fill, LV_OBJ_FLAG_HIDDEN);
}

void app_ui_clock_style_saved(ClockStyle style, bool success) {
    settings_app_clock_style_saved(style, success);
}
