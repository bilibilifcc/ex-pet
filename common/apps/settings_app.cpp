#include "file_access.h"
#include "wallpaper.h"
#include "monochrome_theme.h"
#include "app_icons.h"
#include "settings_app.h"
#include "app_manager.h"
#include "app_registry.h"
#include "lyrics_ui.h"
#include "wifi_settings.h"
#include <cstdio>
#include <algorithm>

namespace {
using namespace monochrome;
lv_obj_t *settings_screen, *password_screen;
lv_timer_t *storage_timer;
lv_obj_t *settings_status, *network_list, *scan_button, *scan_note;
lv_obj_t *selection_title, *selection_note, *connect_button, *password_area, *keyboard, *password_error;
lv_obj_t *show_password;
lv_obj_t *clock_choice_note, *ip_address, *wifi_detail, *choice_detail;
lv_obj_t *choice_detail_title, *choice_list, *usb_choice;
enum class Detail { None, Wifi, Choice };
Detail detail = Detail::None;
size_t inspected_clock;
std::vector<lv_obj_t *> clock_marks;
void show_primary();
void update_clock_choices(ClockStyle style);
enum class Section { Wifi, Clock, Storage, Display, Battery, System };
constexpr int section_count = 6;
Section section = Section::Wifi;
lv_obj_t *sections[section_count], *side_rows[section_count], *side_icons[section_count], *side_labels[section_count];
lv_obj_t *storage_note;
lv_obj_t *file_ip, *file_code, *file_toggle;
std::vector<lv_obj_t *> clock_choices;
ClockUiConfig clock_config;
ClockStyle confirmed_style, pending_style;
bool style_saving;
const lv_font_t *small, *body;
bool localized;
AppWifiActions actions;
bool (*storage_ready)();
DisplayPowerActions display_actions;
BatteryActions battery_actions;
SystemPowerActions power_actions;
AudioVolumeActions volume_actions;
lv_obj_t *volume_slider, *volume_caption;
bool volume_dragging, refreshing_volume;
lv_obj_t *restart_button, *shutdown_button, *power_note;
void power_status();
lv_obj_t *battery_voltage, *battery_percent, *battery_status, *battery_usb;
lv_obj_t *battery_current, *battery_input, *battery_choice, *battery_note;
enum class Choice { Dim, Off, Power, Charge, Wallpaper };
lv_obj_t *wallpaper_choice;
std::vector<std::string> wallpaper_keys;
Choice editing;
void open_choice(lv_event_t *event);
void battery_status_update();

DisplayPowerSettings display_settings;
lv_obj_t *brightness_slider, *brightness_caption, *dim_choice, *off_choice, *display_note;
bool brightness_dragging, refreshing_display;
constexpr uint32_t dim_times[] = {0, 30, 60, 180};
constexpr uint32_t off_times[] = {0, 60, 180, 300, 600};
AppWifiState wifi;
AppWifiNetwork selected;
uint32_t list_revision = UINT32_MAX;

const char *tr(const char *cn, const char *en) { return localized ? cn : en; }

lv_obj_t *button(lv_obj_t *parent, const char *value, int x, int y, int width, int height,
                 lv_event_cb_t clicked, bool primary = false) {
    auto *obj = lv_button_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, height);
    lv_obj_set_style_radius(obj, 12, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(primary ? accent : control), 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(primary ? 0xCCCCCC : 0x404040), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(obj, LV_OPA_50, LV_STATE_DISABLED);
    auto *label = text(obj, value, 0, 0, width - 16, body, primary ? background : foreground);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(label);
    if (clicked) lv_obj_add_event_cb(obj, clicked, LV_EVENT_CLICKED, nullptr);
    return obj;
}

void enable(lv_obj_t *obj, bool enabled) {
    if (enabled) lv_obj_remove_state(obj, LV_STATE_DISABLED);
    else lv_obj_add_state(obj, LV_STATE_DISABLED);
}

void volume_label(int value) {
    char caption[32];
    if (value == 0) lv_label_set_text(volume_caption, tr("静音", "Muted"));
    else {
        snprintf(caption, sizeof(caption), "%d%%", value);
        lv_label_set_text(volume_caption, caption);
    }
}
void volume_changed(lv_event_t *event) {
    if (refreshing_volume) return;
    auto code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) { volume_dragging = true; return; }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) volume_dragging = false;
    else if (code != LV_EVENT_VALUE_CHANGED) return;
    const int value = lv_slider_get_value(volume_slider);
    volume_label(value);
    if (!volume_actions.set || !volume_actions.set(value))
        lv_label_set_text(power_note, tr("音量调整失败", "Volume update failed"));
}
void power_status() {
    if (section != Section::System || !power_note) return;
    SystemPowerState state;
    const bool available = power_actions.request && power_actions.snapshot && power_actions.snapshot(state);
    AudioVolume audio;
    const bool has_volume = volume_actions.set && volume_actions.snapshot && volume_actions.snapshot(audio);
    enable(volume_slider, has_volume && !state.pending);
    if (!volume_dragging) {
        refreshing_volume = true;
        lv_slider_set_value(volume_slider, has_volume ? audio.percent : 0, LV_ANIM_OFF);
        if (has_volume) volume_label(audio.percent);
        else lv_label_set_text(volume_caption, "--");
        refreshing_volume = false;
    }
    enable(restart_button, available && !state.pending);
    enable(shutdown_button, available && !state.pending && state.shutdown_available);
    lv_label_set_text(power_note, !available ? tr("系统服务不可用", "System service unavailable") :
        state.pending ? tr("正在处理…", "Please wait...") : !state.message.empty() ? state.message.c_str() :
        audio.output_failed ? tr("扬声器输出失败", "Speaker output failed") :
        audio.save_failed ? tr("音量已生效，保存失败", "Volume changed but not saved") :
        !state.shutdown_available ? tr("电源管理芯片不可用，暂不能关机", "Power controller unavailable") : "");
}
void power_clicked(lv_event_t *event) {
    const bool shutdown = lv_event_get_target_obj(event) == shutdown_button;
    auto *dialog = lv_msgbox_create(nullptr);
    lv_obj_set_user_data(dialog, reinterpret_cast<void *>(shutdown ? 1 : 0));
    lv_msgbox_add_title(dialog, shutdown ? tr("关机", "Shut down") : tr("重启设备", "Restart device"));
    lv_msgbox_add_text(dialog, shutdown ? tr("确定关闭设备？", "Shut down this device?") :
        tr("确定重启设备？", "Restart this device?"));
    lv_obj_set_style_text_font(dialog, body, 0);
    lv_obj_set_style_bg_color(dialog, lv_color_hex(panel), 0);
    lv_obj_set_style_text_color(dialog, lv_color_hex(foreground), 0);
    lv_obj_set_width(dialog, 620);
    auto *cancel = lv_msgbox_add_footer_button(dialog, tr("取消", "Cancel"));
    auto *confirm = lv_msgbox_add_footer_button(dialog, shutdown ? tr("关机", "Shut down") : tr("重启", "Restart"));
    for (auto *part : {lv_msgbox_get_header(dialog), lv_msgbox_get_content(dialog), lv_msgbox_get_footer(dialog)}) {
        lv_obj_set_style_bg_color(part, lv_color_hex(panel), 0);
        lv_obj_set_style_text_color(part, lv_color_hex(foreground), 0);
    }
    for (auto *action : {cancel, confirm}) {
        lv_obj_set_style_bg_color(action, lv_color_hex(control), 0);
        lv_obj_set_style_bg_color(action, lv_color_hex(0x404040), LV_STATE_PRESSED);
        lv_obj_set_style_text_color(action, lv_color_hex(foreground), 0);
    }
    lv_obj_add_event_cb(cancel, [](lv_event_t *e) {
        lv_msgbox_close(static_cast<lv_obj_t *>(lv_event_get_user_data(e)));
    }, LV_EVENT_CLICKED, dialog);
    lv_obj_add_event_cb(confirm, [](lv_event_t *e) {
        auto *box = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
        const auto action = lv_obj_get_user_data(box) ? SystemPowerCommand::Shutdown : SystemPowerCommand::Restart;
        if (power_actions.request && power_actions.request(action)) {
            lv_msgbox_close(box);
            power_status();
        } else {
            lv_msgbox_close(box);
            lv_label_set_text(power_note, tr("操作未提交，请稍后重试", "Please retry shortly"));
        }
    }, LV_EVENT_CLICKED, dialog);
}
void update_selection() {
    const bool current = wifi.connected && wifi.ssid == selected.ssid;
    lv_label_set_text(selection_title, selected.ssid.c_str());
    const char *status = !wifi.available ? tr("无线服务不可用", "Wi-Fi unavailable") :
        current ? tr("已连接", "Connected") : !selected.supported ? tr("不支持此网络", "Unsupported network") :
        wifi.connecting ? tr("正在连接…", "Connecting...") : wifi.scanning ? tr("正在搜寻…", "Searching...") :
        selected.secured ? tr("需要密码", "Password required") : tr("开放网络", "Open network");
    lv_label_set_text(selection_note, status);
    const std::string ip = wifi.connected && !wifi.ip.empty() ? wifi.ip : "--";
    lv_label_set_text(ip_address, ip.c_str());
    lv_label_set_text(lv_obj_get_child(connect_button, 0), current ? tr("已连接", "Connected") :
        selected.secured ? tr("输入密码", "Enter password") : tr("连接", "Connect"));
    enable(connect_button, wifi.available && !wifi.connecting && !wifi.scanning &&
           !current && !selected.ssid.empty() && selected.supported);
}

void scan(lv_event_t *) {
    if (!actions.scan || !actions.scan()) {
        lv_label_set_text(scan_note, tr("无线服务尚未就绪，请稍后重试", "Wi-Fi is not ready. Try again shortly."));
        return;
    }
    enable(scan_button, false);
    enable(connect_button, false);
    lv_label_set_text(scan_note, "");
}

void storage_status(lv_timer_t *) {
    if (!storage_note || lv_screen_active() != settings_screen || section != Section::Storage) return;
    const bool ready = storage_ready && storage_ready();
    lv_label_set_text(storage_note, ready ? tr("已就绪", "Ready") : tr("内存卡不可用", "SD unavailable"));
    lv_label_set_text(file_ip, wifi.connected ? wifi.ip.c_str() : "--");
    auto code = file_access::code();
    lv_label_set_text(file_code, code ? std::to_string(code).c_str() : "--");
    lv_label_set_text(lv_obj_get_child(file_toggle, 0), code ? tr("关闭远程管理", "Disable access") :
                      tr("开启远程管理（10 分钟）", "Enable for 10 minutes"));
    enable(file_toggle, code || (ready && wifi.connected));
}
void toggle_file_access(lv_event_t *) {
    file_access::toggle();
    storage_status(nullptr);
}
std::string wallpaper_name(const std::string &key) {
    for (auto &preset : wallpaper::presets)
        if (key == preset.key) return tr(preset.cn, preset.en);
    return key;
}
void wallpaper_status() {
    using wallpaper::Status;
    const auto &state = wallpaper::state();
    const auto status = state.status;
    enable(wallpaper_choice, status != Status::Unavailable && status != Status::Loading);
    std::string value;
    switch (status) {
        case Status::Unavailable: value = "--"; break;
        case Status::Loading: value = tr("加载中…", "Loading..."); break;
        case Status::ReadFailed: value = tr("加载失败，请重选", "Load failed, retry"); break;
        case Status::SaveFailed: value = tr("已应用，保存失败", "Applied, save failed"); break;
        case Status::Ready: value = wallpaper_name(state.current); break;
    }
    if (status != Status::Unavailable && status != Status::Loading) value += "  " LV_SYMBOL_RIGHT;
    lv_label_set_text(lv_obj_get_child(wallpaper_choice, 1), value.c_str());
}
void display_status() {
    if (section != Section::Display) return;
    wallpaper_status();
    if (!display_actions.snapshot) return;
    DisplayPowerState state;
    if (!display_actions.snapshot(state)) return;
    enable(brightness_slider, state.ready); enable(dim_choice, state.ready); enable(off_choice, state.ready); enable(usb_choice, state.ready);
    const bool error = !state.ready || state.message.find("失败") != std::string::npos;
    lv_label_set_text(display_note, !state.ready ? tr("亮度控制不可用", "Display unavailable") : error ? state.message.c_str() : "");
    if (!state.ready || brightness_dragging) return;
    refreshing_display = true;
    display_settings = state.settings;
    lv_slider_set_value(brightness_slider, display_settings.brightness, LV_ANIM_OFF);
    char caption[24]; snprintf(caption, sizeof(caption), "%u%%", unsigned(display_settings.brightness));
    lv_label_set_text(brightness_caption, caption);
    auto timeout = [](unsigned seconds) -> std::string {
        if (!seconds) return tr("关闭", "Never");
        if (seconds < 60) return std::to_string(seconds) + tr(" 秒", " s");
        return std::to_string(seconds / 60) + tr(" 分钟", " min");
    };
    lv_label_set_text(lv_obj_get_child(dim_choice, 1), (timeout(display_settings.dim_seconds) + "  " LV_SYMBOL_RIGHT).c_str());
    lv_label_set_text(lv_obj_get_child(off_choice, 1), (timeout(display_settings.off_seconds) + "  " LV_SYMBOL_RIGHT).c_str());
    lv_label_set_text(lv_obj_get_child(usb_choice, 1), display_settings.awake_on_usb ?
        tr("开启  " LV_SYMBOL_RIGHT, "On  " LV_SYMBOL_RIGHT) : tr("关闭  " LV_SYMBOL_RIGHT, "Off  " LV_SYMBOL_RIGHT));
    refreshing_display = false;
}
void settings_tick(lv_timer_t *) { storage_status(nullptr); display_status(); battery_status_update(); power_status(); }
void display_changed(lv_event_t *event) {
    if (refreshing_display) return;
    auto code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) { brightness_dragging = true; return; }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) brightness_dragging = false;
    else if (code != LV_EVENT_VALUE_CHANGED) return;
    display_settings.brightness = lv_slider_get_value(brightness_slider);
    char caption[24]; snprintf(caption, sizeof(caption), "%u%%", unsigned(display_settings.brightness));
    lv_label_set_text(brightness_caption, caption);
    bool queued = display_actions.configure && display_actions.configure(display_settings);
    lv_label_set_text(display_note, queued ? "" : tr("设置未生效，请重试", "Please try again"));
}
void battery_status_update() {
    if (section != Section::Battery || !battery_choice) return;
    BatteryState state;
    const bool available = battery_actions.snapshot && battery_actions.snapshot(state) && state.available;
    char value[128];
    if (available && state.present && state.millivolts > 0)
        snprintf(value, sizeof(value), tr("%d.%03d V", "%d.%03d V"), state.millivolts / 1000, state.millivolts % 1000);
    else snprintf(value, sizeof(value), "%s", tr("--", "--"));
    lv_label_set_text(battery_voltage, value);
    if (available && state.present && state.percent >= 0)
        snprintf(value, sizeof(value), tr("%d%%", "%d%%"), state.percent);
    else snprintf(value, sizeof(value), "%s", tr("--", "--"));
    lv_label_set_text(battery_percent, value);
    const char *status = !available ? tr("读取不可用", "Unavailable") : !state.present ? tr("未连接电池", "No battery") :
        state.discharging ? tr("放电中", "Discharging") : state.charged ? tr("已充满", "Full") :
        state.charging ? (state.charge_stage == 0 ? tr("涓流充电", "Trickle charging") :
            state.charge_stage == 1 ? tr("预充电", "Precharging") : state.charge_stage == 2 ? tr("恒流充电", "CC charging") :
            state.charge_stage == 3 ? tr("恒压充电", "CV charging") : tr("充电中", "Charging")) : tr("未充电", "Not charging");
    lv_label_set_text(battery_status, status);
    lv_label_set_text(battery_usb, !available ? tr("--", "--") : state.usb_power ?
        tr("已连接", "Connected") : tr("未连接", "Disconnected"));
    if (available && state.charge_milliamps >= 0)
        snprintf(value, sizeof(value), tr("%d mA", "%d mA"), state.charge_milliamps);
    else snprintf(value, sizeof(value), "%s", tr("--", "--"));
    lv_label_set_text(battery_current, value);
    if (available && state.input_limit_milliamps >= 0)
        snprintf(value, sizeof(value), tr("%d mA", "%d mA"), state.input_limit_milliamps);
    else snprintf(value, sizeof(value), "%s", tr("--", "--"));
    lv_label_set_text(battery_input, value);
    enable(battery_choice, available && state.present && !state.applying);
    lv_label_set_text(lv_obj_get_child(battery_choice, 1), state.applying ? tr("设置中…", "Saving...") :
        available && state.charge_milliamps >= 0 ? (std::to_string(state.charge_milliamps) + " mA  " LV_SYMBOL_RIGHT).c_str() : "--");
    const char *note = !available ? tr("电池信息读取失败", "Battery unavailable") : !state.message.empty() ? state.message.c_str() :
        state.thermal_limited ? tr("温度限制充电中", "Thermal regulation active") : state.input_limited ? tr("USB 输入限流中", "USB current limit active") :
        "";
    lv_label_set_text(battery_note, note);
}
void show_primary() {
    detail = Detail::None;
    lv_obj_add_flag(wifi_detail, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(choice_detail, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < section_count; ++i) {
        if (i == int(section)) lv_obj_remove_flag(sections[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(sections[i], LV_OBJ_FLAG_HIDDEN);
    }
}
void settings_back() {
    if (detail != Detail::None) show_primary();
    else app_manager_home();
}
void back_to_primary(lv_event_t *) { show_primary(); }
void open_detail(Detail next) {
    detail = next;
    for (auto *page : sections) lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    if (next == Detail::Wifi) {
        lv_obj_remove_flag(wifi_detail, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(choice_detail, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(wifi_detail, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(choice_detail, LV_OBJ_FLAG_HIDDEN);
    }
}
lv_obj_t *list_row(lv_obj_t *parent, const char *name, int y, lv_event_cb_t callback, void *data) {
    auto *row = lv_button_create(parent);
    lv_obj_set_pos(row, 0, y); lv_obj_set_size(row, 914, 68);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_style_radius(row, 0, 0);
    lv_obj_set_style_shadow_width(row, 0, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(panel), 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(control), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(row, lv_color_hex(border), 0);
    auto *caption = text(row, name, 20, 0, 680, body);
    lv_obj_align(caption, LV_ALIGN_LEFT_MID, 20, 0);
    lv_obj_add_event_cb(row, callback, LV_EVENT_CLICKED, data);
    return row;
}
lv_obj_t *row_mark(lv_obj_t *row, const char *value) {
    auto *mark = text(row, value, 0, 0, 170, body, muted);
    lv_obj_set_style_text_align(mark, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(mark, LV_ALIGN_RIGHT_MID, -20, 0);
    return mark;
}
void choose_clock_style(lv_event_t *);
void inspect_clock(lv_event_t *event) {
    inspected_clock = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    choose_clock_style(event);
}
void select_option(lv_event_t *event) {
    const unsigned value = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    show_primary();
    if (editing == Choice::Wallpaper) {
        if (value < wallpaper_keys.size()) wallpaper::select(wallpaper_keys[value]);
        wallpaper_status();
        return;
    }
    if (editing == Choice::Charge) {
        if (!battery_actions.configure || !battery_actions.configure(value))
            lv_label_set_text(battery_note, tr("设置未提交，请稍后重试", "Please retry shortly"));
        else battery_status_update();
        return;
    }
    auto next = display_settings;
    if (editing == Choice::Power) next.awake_on_usb = value;
    else if (editing == Choice::Dim) next.dim_seconds = value;
    else next.off_seconds = value;
    if (display_actions.configure && display_actions.configure(next)) display_status();
    else lv_label_set_text(display_note, tr("设置未生效，请重试", "Please try again"));
}
void open_choice(lv_event_t *event) {
    editing = static_cast<Choice>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    auto *target = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
    lv_label_set_text(choice_detail_title, lv_label_get_text(lv_obj_get_child(target, 0)));
    lv_obj_clean(choice_list);
    int y = 0, selected_y = 0;
    auto option = [&](unsigned value, const std::string &label, bool selected) {
        auto *row = list_row(choice_list, label.c_str(), y, select_option, reinterpret_cast<void *>(uintptr_t(value)));
        if (selected) { row_mark(row, LV_SYMBOL_OK); selected_y = y; }
        y += 68;
    };
    if (editing == Choice::Wallpaper) {
        const auto &state = wallpaper::state();
        // Keep row IDs stable if a Wi-Fi upload completes while this list is open.
        wallpaper_keys.clear();
        for (auto &preset : wallpaper::presets) wallpaper_keys.push_back(preset.key);
        wallpaper_keys.insert(wallpaper_keys.end(), state.files.begin(), state.files.end());
        for (size_t i = 0; i < wallpaper_keys.size(); ++i) {
            const auto &key = wallpaper_keys[i];
            option(i, wallpaper_name(key), key == state.current);
        }
    } else if (editing == Choice::Charge) {
        BatteryState state;
        if (!battery_actions.snapshot || !battery_actions.snapshot(state) || !state.available || !state.present || state.applying) return;
        for (int m : battery_charge_steps) option(m, std::to_string(m) + " mA", m == state.charge_milliamps);
    } else if (editing == Choice::Power) {
        option(0, tr("关闭", "Off"), !display_settings.awake_on_usb);
        option(1, tr("开启", "On"), display_settings.awake_on_usb);
    } else {
        auto list = [&](auto &times, unsigned current) {
            for (auto t : times) option(t, !t ? std::string(tr("关闭", "Never")) :
                t < 60 ? std::to_string(t) + tr(" 秒", " s") : std::to_string(t / 60) + tr(" 分钟", " min"), t == current);
        };
        if (editing == Choice::Dim) list(dim_times, display_settings.dim_seconds);
        else list(off_times, display_settings.off_seconds);
    }
    open_detail(Detail::Choice);
    lv_obj_update_layout(choice_list);
    lv_obj_scroll_to_y(choice_list, std::max(0, selected_y - 68), LV_ANIM_OFF);
}
lv_obj_t *choice_row(lv_obj_t *page, const char *label, int y, Choice choice) {
    auto *row = list_row(page, label, y, open_choice, reinterpret_cast<void *>(uintptr_t(choice)));
    lv_obj_set_x(row, 24);
    row_mark(row, "--");
    return row;
}
lv_obj_t *info_row(lv_obj_t *page, const char *label, int y) {
    text(page, label, 44, y, 310, body, muted);
    auto *value = text(page, "--", 364, y, 554, body);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
    return value;
}
void scroll_page(lv_obj_t *page) {
    lv_obj_add_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(page, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_AUTO);
    scrollbar(page);
}
void show_section(Section next, bool request_scan = true) {
    section = next;
    show_primary();
    for (int i = 0; i < section_count; ++i) {
        const bool current = i == int(section);
        if (current) lv_obj_remove_flag(sections[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(sections[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(side_rows[i], lv_color_hex(current ? accent : panel), 0);
        lv_obj_set_style_bg_color(side_rows[i], lv_color_hex(current ? 0xCCCCCC : 0x404040), LV_STATE_PRESSED);
        lv_obj_set_style_text_color(side_labels[i], lv_color_hex(current ? background : foreground), 0);
        lv_obj_set_style_image_recolor(side_icons[i], lv_color_hex(current ? background : foreground), 0);
    }
    if (section == Section::Storage) storage_status(nullptr);
    if (section == Section::Display) display_status();
    if (section == Section::System) power_status();
    if (section == Section::Battery) { battery_status_update(); }
    if (request_scan && section == Section::Wifi && wifi.available && !wifi.connecting && !wifi.scanning) scan(nullptr);
}
void choose_section(lv_event_t *event) {
    auto next = static_cast<Section>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (next != section || detail != Detail::None) show_section(next);
}

void update_clock_choices(ClockStyle style) {
    for (size_t i = 0; i < clock_choices.size(); ++i) {
        const auto &info = clock_ui_style_info(i);
        lv_label_set_text(clock_marks[i], info.id == style ? tr("使用中", "In use") : LV_SYMBOL_RIGHT);
    }
}

void choose_clock_style(lv_event_t *) {
    if (style_saving) return;
    size_t index = inspected_clock;
    if (index >= clock_ui_style_count()) return;
    ClockStyle style = clock_ui_style_info(index).id;
    if (style == confirmed_style) return;
    if (!clock_config.save_style || !clock_config.save_style(style)) {
        lv_label_set_text(clock_choice_note, tr("暂时无法保存，请稍后重试", "Unable to save. Please retry."));
        return;
    }
    pending_style = style;
    style_saving = true;
    app_registry_set_clock_style(style);
    update_clock_choices(style);
    lv_label_set_text(clock_choice_note, "");
}

void choose_network(lv_event_t *event) {
    size_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (index >= wifi.networks.size()) return;
    selected = wifi.networks[index];
    update_selection();
    lv_label_set_text(settings_status, "");
    open_detail(Detail::Wifi);
}

void render_networks() {
    lv_obj_clean(network_list);
    int y = 0;
    for (size_t i = 0; i < wifi.networks.size(); ++i) {
        const auto &network = wifi.networks[i];
        auto *row = list_row(network_list, network.ssid.c_str(), y, choose_network, reinterpret_cast<void *>(i));
        row_mark(row, wifi.connected && wifi.ssid == network.ssid ? tr("已连接", "Connected") : LV_SYMBOL_RIGHT);
        y += 68;
    }
    if (wifi.networks.empty()) text(network_list,
        wifi.scanning ? tr("正在搜寻…", "Searching...") : tr("暂无网络", "No networks"), 20, 34, 874, body, muted);

}

void cancel_password(lv_event_t *) {
    lv_textarea_set_text(password_area, "");
    lv_screen_load(settings_screen);
}

bool submit(const char *password) {
    LyricsWifiSettings credentials;
    if (selected.secured && !password[0]) {
        lv_label_set_text(password_error, tr("请输入 Wi-Fi 密码", "Enter the Wi-Fi password."));
        return false;
    }
    if (!lyrics_wifi_credentials(selected.ssid.c_str(), password, credentials)) {
        lv_label_set_text(password_error, tr("密码需为 8～63 字节，或 64 位十六进制密钥", "Use 8-63 bytes, or a 64-digit hexadecimal key."));
        return false;
    }
    bool queued = actions.connect && actions.connect(credentials.ssid, credentials.password);
    credentials = {};
    if (!queued) {
        lv_label_set_text(password_error, tr("连接请求未提交，请稍后重试", "Could not submit the request. Please retry."));
        return false;
    }
    lv_textarea_set_text(password_area, "");
    enable(connect_button, false);
    lv_label_set_text(settings_status, tr("正在连接所选网络…", "Connecting to the selected network..."));
    lv_screen_load(settings_screen);
    return true;
}

void keyboard_event(lv_event_t *event) {
    if (lv_event_get_code(event) == LV_EVENT_CANCEL) cancel_password(nullptr);
    else if (lv_event_get_code(event) == LV_EVENT_READY) submit(lv_textarea_get_text(password_area));
}

void toggle_password(lv_event_t *event) {
    bool visible = lv_obj_has_state(lv_event_get_target_obj(event), LV_STATE_CHECKED);
    lv_textarea_set_password_mode(password_area, !visible);
}

void connect_selected(lv_event_t *) {
    if (selected.ssid.empty() || wifi.connecting || wifi.scanning) return;
    if (!selected.secured) { submit(""); return; }
    lv_textarea_set_text(password_area, "");
    lv_textarea_set_password_mode(password_area, true);
    lv_obj_remove_state(show_password, LV_STATE_CHECKED);
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_label_set_text(password_error, "");
    auto *heading = static_cast<lv_obj_t *>(lv_obj_get_user_data(password_screen));
    lv_label_set_text(heading, selected.ssid.c_str());
    lv_screen_load(password_screen);
    lv_obj_add_state(password_area, LV_STATE_FOCUSED);
}
} // namespace

lv_obj_t *settings_app_create(const AppServices &services) {
    if (settings_screen) return settings_screen;
    storage_ready = services.storage_ready;
    display_actions = services.display;
    battery_actions = services.battery;
    power_actions = services.power;
    volume_actions = services.volume;
    actions = services.wifi;
    clock_config = services.clock;
    confirmed_style = clock_config.initial;
    localized = lyrics_ui_small_font() != nullptr;
    small = localized ? lyrics_ui_small_font() : LV_FONT_DEFAULT;
    body = localized ? lyrics_ui_body_font() : LV_FONT_DEFAULT;
    settings_screen = monochrome::screen(small);
    lv_obj_add_flag(settings_screen, LV_OBJ_FLAG_CLICKABLE);
    text(settings_screen, tr("设置", "Settings"), 32, 22, 700, lyrics_ui_title_font() ? lyrics_ui_title_font() : body);
    auto *sidebar = card(settings_screen, 24, 82, 240, 342);
    lv_obj_set_style_border_width(sidebar, 0, 0);
    const char *names_cn[] = {"Wi-Fi 设置", "时钟风格", "文件管理", "显示与省电", "电池管理", "系统"};
    const char *names_en[] = {"Wi-Fi", "Clock style", "Files", "Display", "Battery", "System"};
    const AppIcon icons[] = {AppIcon::Wifi, AppIcon::Clock, AppIcon::Wifi, AppIcon::Settings, AppIcon::Battery, AppIcon::Settings};
    auto *right_panel = card(settings_screen, 292, 82, 964, 342);
    lv_obj_set_style_clip_corner(right_panel, true, 0);
    for (int i = 0; i < section_count; ++i) {
        auto *row = lv_button_create(sidebar);
        side_rows[i] = row;
        lv_obj_set_pos(row, 12, 8 + i * 54); lv_obj_set_size(row, 216, 50);
        lv_obj_set_style_radius(row, 14, 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(panel), 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        side_icons[i] = app_icon_create(row, icons[i], 28);
        lv_obj_set_pos(side_icons[i], 14, 11);
        side_labels[i] = text(row, localized ? names_cn[i] : names_en[i], 56, 0, 150, body);
        lv_obj_align(side_labels[i], LV_ALIGN_LEFT_MID, 56, 0);
        lv_obj_add_event_cb(row, choose_section, LV_EVENT_CLICKED, reinterpret_cast<void *>(uintptr_t(i)));
        sections[i] = lv_obj_create(right_panel);
        lv_obj_remove_style_all(sections[i]);
        lv_obj_set_pos(sections[i], 0, 0); lv_obj_set_size(sections[i], 962, 340);
        lv_obj_remove_flag(sections[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(sections[i], LV_OBJ_FLAG_SCROLLABLE);
    }
    auto content_layer = [right_panel]() {
        auto *obj = lv_obj_create(right_panel);
        lv_obj_remove_style_all(obj); lv_obj_set_pos(obj, 0, 0); lv_obj_set_size(obj, 962, 340);
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE); lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
        return obj;
    };
    auto *wifi_page = sections[0];
    text(wifi_page, "Wi-Fi", 24, 22, 340, body);
    scan_button = button(wifi_page, tr("搜寻", "Search"), 794, 14, 144, 52, scan);
    scan_note = text(wifi_page, "", 342, 24, 420, body, muted);
    network_list = lv_obj_create(wifi_page);
    lv_obj_remove_style_all(network_list);
    lv_obj_set_pos(network_list, 24, 82); lv_obj_set_size(network_list, 914, 234);
    lv_obj_set_scroll_dir(network_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(network_list, LV_SCROLLBAR_MODE_AUTO); scrollbar(network_list);
    wifi_detail = content_layer();
    button(wifi_detail, tr(LV_SYMBOL_LEFT "  返回", LV_SYMBOL_LEFT "  Back"), 20, 14, 124, 52, back_to_primary);
    selection_title = text(wifi_detail, "", 168, 23, 756, body);
    selection_note = info_row(wifi_detail, tr("状态", "Status"), 100);
    ip_address = info_row(wifi_detail, tr("本机 IP", "Device IP"), 160);
    connect_button = button(wifi_detail, tr("输入密码", "Enter password"), 28, 216, 900, 58, connect_selected, true);
    settings_status = text(wifi_detail, "", 28, 292, 900, body, muted);

    auto *clock_page = sections[1];
    text(clock_page, tr("时钟风格", "Clock styles"), 24, 22, 840, body);
    auto *clock_list = lv_obj_create(clock_page); lv_obj_remove_style_all(clock_list);
    lv_obj_set_pos(clock_list, 24, 82); lv_obj_set_size(clock_list, 914, 234);
    lv_obj_set_scroll_dir(clock_list, LV_DIR_VER); scrollbar(clock_list);
    for (size_t i = 0; i < clock_ui_style_count(); ++i) {
        const auto &info = clock_ui_style_info(i);
        auto *row = list_row(clock_list, localized ? info.name_cn : info.name_en, int(i) * 68, inspect_clock, reinterpret_cast<void *>(i));
        clock_choices.push_back(row); clock_marks.push_back(row_mark(row, ""));
    }
    choice_detail = content_layer();
    button(choice_detail, tr(LV_SYMBOL_LEFT "  返回", LV_SYMBOL_LEFT "  Back"), 20, 14, 124, 52, back_to_primary);
    choice_detail_title = text(choice_detail, "", 168, 23, 756, body);
    choice_list = lv_obj_create(choice_detail);
    lv_obj_remove_style_all(choice_list);
    lv_obj_set_pos(choice_list, 24, 82); lv_obj_set_size(choice_list, 914, 234);
    scroll_page(choice_list);
    clock_choice_note = text(clock_page, "", 350, 22, 566, body, muted);
    update_clock_choices(confirmed_style);

    auto *files = sections[2];
    text(files, tr("Wi-Fi 文件管理", "Wi-Fi files"), 24, 20, 840, body);
    storage_note = info_row(files, tr("存储状态", "Storage"), 78);
    file_ip = info_row(files, tr("本机 IP", "Device IP"), 136);
    file_code = info_row(files, tr("连接码", "Access code"), 194);
    file_toggle = button(files, "", 28, 254, 900, 58, toggle_file_access, true);
    storage_timer = lv_timer_create(settings_tick, 500, nullptr); lv_timer_pause(storage_timer);

    auto *display_page = sections[3];
    text(display_page, tr("显示与省电", "Display"), 24, 22, 840, body);
    text(display_page, tr("屏幕亮度", "Brightness"), 28, 80, 500, body);
    brightness_caption = text(display_page, "100%", 790, 80, 138, body);
    lv_obj_set_style_text_align(brightness_caption, LV_TEXT_ALIGN_RIGHT, 0);
    brightness_slider = lv_slider_create(display_page);
    lv_obj_set_pos(brightness_slider, 40, 136); lv_obj_set_size(brightness_slider, 876, 8);
    lv_slider_set_range(brightness_slider, 10, 100);
    lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(control), LV_PART_MAIN);
    lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(accent), LV_PART_KNOB);
    lv_obj_add_event_cb(brightness_slider, display_changed, LV_EVENT_ALL, nullptr);
    scroll_page(display_page);
    wallpaper_choice = choice_row(display_page, tr("首页壁纸", "Wallpaper"), 172, Choice::Wallpaper);
    lv_obj_set_width(lv_obj_get_child(wallpaper_choice, 0), 300);
    lv_obj_set_width(lv_obj_get_child(wallpaper_choice, 1), 540);
    dim_choice = choice_row(display_page, tr("自动降低亮度", "Dim after"), 240, Choice::Dim);
    off_choice = choice_row(display_page, tr("自动熄背光", "Backlight off"), 308, Choice::Off);
    usb_choice = choice_row(display_page, tr("外接电源时保持常亮", "Keep awake on USB power"), 376, Choice::Power);
    display_note = text(display_page, "", 44, 462, 874, body, muted);
    for (auto *item : {brightness_slider, dim_choice, off_choice, usb_choice}) enable(item, false);

    auto *battery_page = sections[4];
    scroll_page(battery_page);
    text(battery_page, tr("电池管理", "Battery"), 24, 22, 840, body);
    battery_percent = info_row(battery_page, tr("电量", "Battery"), 84);
    battery_voltage = info_row(battery_page, tr("电压", "Voltage"), 144);
    battery_status = info_row(battery_page, tr("状态", "Status"), 204);
    battery_usb = info_row(battery_page, tr("外接电源", "USB power"), 264);
    battery_current = info_row(battery_page, tr("目标电流", "Target current"), 324);
    battery_input = info_row(battery_page, tr("USB 限流", "USB limit"), 384);
    battery_choice = choice_row(battery_page, tr("充电档位", "Charge level"), 428, Choice::Charge);
    battery_note = text(battery_page, "", 44, 514, 874, body, muted);
    enable(battery_choice, false);

    auto *system_page = sections[5];
    text(system_page, tr("系统", "System"), 24, 22, 840, body);
    scroll_page(system_page);
    text(system_page, tr("扬声器音量", "Speaker volume"), 28, 82, 268, body);
    volume_caption = text(system_page, "--", 796, 82, 132, body);
    lv_obj_set_style_text_align(volume_caption, LV_TEXT_ALIGN_RIGHT, 0);
    volume_slider = lv_slider_create(system_page);
    lv_obj_set_pos(volume_slider, 316, 96);
    lv_obj_set_size(volume_slider, 450, 10);
    lv_obj_set_ext_click_area(volume_slider, 20);
    lv_slider_set_range(volume_slider, 0, 100);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(control), LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(accent), LV_PART_KNOB);
    lv_obj_add_event_cb(volume_slider, volume_changed, LV_EVENT_ALL, nullptr);
    enable(volume_slider, false);
    restart_button = button(system_page, tr("重启设备", "Restart device"), 28, 148, 900, 60, power_clicked);
    shutdown_button = button(system_page, tr("关机", "Shut down"), 28, 222, 900, 60, power_clicked);
    power_note = text(system_page, "", 28, 292, 900, body, muted);
    enable(restart_button, false); enable(shutdown_button, false);

    password_screen = monochrome::screen(small);
    button(password_screen, tr(LV_SYMBOL_LEFT "  返回", LV_SYMBOL_LEFT "  Back"), 24, 14, 140, 46, cancel_password);
    auto *password_heading = text(password_screen, "", 170, 20, 1060, body);
    lv_obj_set_user_data(password_screen, password_heading);
    password_error = text(password_screen, "", 32, 66, 1190, small, foreground);
    password_area = lv_textarea_create(password_screen);
    lv_obj_set_pos(password_area, 32, 99); lv_obj_set_size(password_area, 998, 54);
    lv_textarea_set_one_line(password_area, true);
    lv_textarea_set_max_length(password_area, 64);
    lv_textarea_set_password_mode(password_area, true);
    lv_textarea_set_password_show_time(password_area, 0);
    lv_textarea_set_placeholder_text(password_area, tr("输入 Wi-Fi 密码", "Enter Wi-Fi password"));
    lv_obj_set_style_text_font(password_area, body, 0);
    lv_obj_set_style_outline_width(password_area, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_bg_color(password_area, lv_color_hex(panel), 0);
    lv_obj_set_style_text_color(password_area, lv_color_hex(foreground), 0);
    lv_obj_set_style_border_color(password_area, lv_color_hex(accent), LV_STATE_FOCUSED);
    lv_obj_set_style_bg_color(password_area, lv_color_hex(foreground), LV_PART_CURSOR);
    show_password = lv_checkbox_create(password_screen);
    lv_obj_set_pos(show_password, 1060, 113);
    lv_checkbox_set_text(show_password, tr("显示密码", "Show"));
    lv_obj_set_style_text_font(show_password, small, 0);
    lv_obj_set_style_bg_color(show_password, lv_color_hex(control), LV_PART_INDICATOR);
    const lv_style_selector_t checked = lv_style_selector_t(LV_PART_INDICATOR) | LV_STATE_CHECKED;
    lv_obj_set_style_bg_color(show_password, lv_color_hex(accent), checked);
    lv_obj_set_style_text_color(show_password, lv_color_hex(background), checked);
    lv_obj_set_style_border_color(show_password, lv_color_hex(border), LV_PART_INDICATOR);
    lv_obj_add_event_cb(show_password, toggle_password, LV_EVENT_VALUE_CHANGED, nullptr);
    keyboard = lv_keyboard_create(password_screen);
    lv_obj_set_size(keyboard, 1232, 266);
    // Keyboard defaults to BOTTOM_MID; use page coordinates for the input layout.
    lv_obj_align(keyboard, LV_ALIGN_TOP_LEFT, 24, 170);
    lv_keyboard_set_textarea(keyboard, password_area);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(background), 0);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(control), LV_PART_ITEMS);
    lv_obj_set_style_text_color(keyboard, lv_color_hex(foreground), LV_PART_ITEMS);
    lv_obj_set_style_text_font(keyboard, body, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(accent), lv_style_selector_t(LV_PART_ITEMS) | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(keyboard, lv_color_hex(background), lv_style_selector_t(LV_PART_ITEMS) | LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(accent), lv_style_selector_t(LV_PART_ITEMS) | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(keyboard, lv_color_hex(background), lv_style_selector_t(LV_PART_ITEMS) | LV_STATE_CHECKED);
    lv_obj_add_event_cb(keyboard, keyboard_event, LV_EVENT_ALL, nullptr);

    LV_ASSERT(app_manager_bind_page("settings", settings_screen, true, settings_back));
    LV_ASSERT(app_manager_bind_page("settings", password_screen, true, [] { cancel_password(nullptr); }));
    show_section(Section::Wifi, false);
    settings_app_update_wifi(wifi);
    return settings_screen;
}

void settings_app_enter() {
    if (lv_screen_active() != settings_screen) return;
    lv_timer_resume(storage_timer);
    settings_tick(nullptr);
    if (section == Section::Wifi && detail == Detail::None && wifi.available && !wifi.connecting && !wifi.scanning) scan(nullptr);
}

void settings_app_leave() { if (storage_timer) lv_timer_pause(storage_timer); }

void settings_app_update_wifi(const AppWifiState &state) {
    bool connection_changed = wifi.connected != state.connected || wifi.ssid != state.ssid;
    wifi = state;
    if (!settings_screen) return;
    const bool error = wifi.message.find("失败") != std::string::npos || wifi.message.find("超时") != std::string::npos ||
        wifi.message.find("无法") != std::string::npos || wifi.message.find("未就绪") != std::string::npos;
    lv_label_set_text(settings_status, error ? wifi.message.c_str() : "");
    lv_label_set_text(scan_note, error && !wifi.connecting ? tr("搜寻或连接失败", "Wi-Fi error") : "");
    enable(scan_button, wifi.available && !wifi.scanning && !wifi.connecting);
    lv_label_set_text(lv_obj_get_child(scan_button, 0), wifi.scanning ? tr("搜寻中…", "Searching...") : tr("搜寻", "Search"));
    if (list_revision != wifi.revision || connection_changed) {
        list_revision = wifi.revision;
        render_networks();
    }
    update_selection();
}

void settings_app_clock_style_saved(ClockStyle style, bool success) {
    if (!clock_choice_note || !style_saving || style != pending_style) return;
    style_saving = false;
    if (success) confirmed_style = style;
    else app_registry_set_clock_style(confirmed_style);
    update_clock_choices(confirmed_style);
    lv_label_set_text(clock_choice_note, success ? "" : tr("应用失败，请重试", "Could not apply. Try again."));
}
