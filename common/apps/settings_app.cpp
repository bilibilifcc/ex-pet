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
lv_obj_t *clock_choice_note, *ip_address, *wifi_detail, *clock_detail;
lv_obj_t *clock_detail_title, *clock_detail_description, *clock_apply;
enum class Detail { None, Wifi, Clock };
Detail detail = Detail::None;
size_t inspected_clock;
std::vector<lv_obj_t *> clock_marks;
void show_primary();
void update_clock_choices(ClockStyle style);
enum class Section { Wifi, Clock, Storage, Display, Battery };
constexpr int section_count = 5;
Section section = Section::Wifi;
lv_obj_t *sections[section_count], *side_rows[section_count], *side_icons[section_count], *side_labels[section_count];
lv_obj_t *storage_note;
lv_obj_t *usb_button;
bool usb_requested;
std::vector<lv_obj_t *> clock_choices;
ClockUiConfig clock_config;
ClockStyle confirmed_style, pending_style;
bool style_saving;
const lv_font_t *small, *body;
bool localized;
AppWifiActions actions;
MusicActions music_actions;
DisplayPowerActions display_actions;
BatteryActions battery_actions;
lv_obj_t *battery_voltage, *battery_percent, *battery_status, *battery_usb;
lv_obj_t *battery_current, *battery_input, *battery_choice, *battery_apply, *battery_note;
bool battery_choice_dirty, refreshing_battery;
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

void update_selection() {
    const bool current = wifi.connected && wifi.ssid == selected.ssid;
    lv_label_set_text(selection_title, selected.ssid.c_str());
    const char *status = !wifi.available ? tr("无线服务不可用", "Wi-Fi unavailable") :
        current ? tr("已连接", "Connected") : !selected.supported ? tr("不支持此网络", "Unsupported network") :
        wifi.connecting ? tr("正在连接…", "Connecting...") : wifi.scanning ? tr("正在搜寻…", "Searching...") :
        selected.secured ? tr("需要密码", "Password required") : tr("开放网络", "Open network");
    lv_label_set_text(selection_note, status);
    const std::string ip = tr("本机 IP: ", "Device IP: ") + (wifi.connected && !wifi.ip.empty() ? wifi.ip : "--");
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
    if (!storage_note || !music_actions.snapshot || lv_screen_active() != settings_screen || section != Section::Storage) return;
    MusicSnapshot snapshot;
    if (!music_actions.snapshot(snapshot)) return;
    lv_label_set_text(lv_obj_get_child(usb_button, 0), snapshot.usb_mode ?
        tr("退出文件模式", "Exit file mode") : tr("进入文件模式", "Enter file mode"));
    if (usb_requested && !snapshot.message.empty()) lv_label_set_text(storage_note, snapshot.message.c_str());
    else lv_label_set_text(storage_note, snapshot.usb_mode ? tr("电脑文件模式", "USB file mode") : snapshot.storage_ready ? tr("本地使用", "Local mode") : tr("内存卡不可用", "SD unavailable"));
}
void usb_mode(lv_event_t *) {
    MusicSnapshot snapshot;
    bool exiting = music_actions.snapshot && music_actions.snapshot(snapshot) && snapshot.usb_mode;
    auto *dialog = lv_msgbox_create(nullptr);
    lv_obj_set_user_data(dialog, reinterpret_cast<void *>(exiting ? 1 : 0));
    lv_msgbox_add_title(dialog, exiting ? "退出 USB 文件模式" : "USB 文件模式");
    lv_msgbox_add_text(dialog, exiting ?
        "请先在电脑安全弹出 SD 卡，再点击退出。开发板将自动重启，重新加载资源并恢复本地音乐模式。" :
        "将停止音乐播放并把 SD 卡交给电脑。复制完成后请安全弹出，再从这里退出 USB 文件模式。");
    lv_obj_set_style_text_font(dialog, small, 0);
    lv_obj_set_style_bg_color(dialog, lv_color_hex(panel), 0);
    lv_obj_set_style_text_color(dialog, lv_color_hex(foreground), 0);
    lv_obj_set_width(dialog, 760);
    auto *close = lv_msgbox_add_close_button(dialog);
    lv_obj_set_style_bg_color(close, lv_color_hex(control), 0);
    lv_obj_set_style_bg_color(close, lv_color_hex(0x404040), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(close, lv_color_hex(foreground), 0);
    for (auto *part : {lv_msgbox_get_header(dialog), lv_msgbox_get_content(dialog)}) {
        lv_obj_set_style_bg_color(part, lv_color_hex(panel), 0);
        lv_obj_set_style_text_color(part, lv_color_hex(foreground), 0);
    }
    auto *confirm = lv_msgbox_add_footer_button(dialog, exiting ? "退出并重启" : "进入 USB 文件模式");
    lv_obj_set_style_bg_color(lv_msgbox_get_footer(dialog), lv_color_hex(panel), 0);
    lv_obj_set_style_bg_color(confirm, lv_color_hex(control), 0);
    lv_obj_set_style_bg_color(confirm, lv_color_hex(0x404040), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(confirm, lv_color_hex(foreground), 0);
    lv_obj_add_event_cb(confirm, [](lv_event_t *e) {
        auto *box = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
        bool exiting = lv_obj_get_user_data(box) != nullptr;
        if (music_actions.request && music_actions.request(exiting ? MusicCommand::UsbExit : MusicCommand::Usb, 0)) {
            usb_requested = true;
            lv_label_set_text(storage_note, exiting ? "正在检查电脑弹出状态…" : "正在停止播放并交接 SD 卡…");
            lv_msgbox_close(box);
        }
    }, LV_EVENT_CLICKED, dialog);
}
void display_status() {
    if (section != Section::Display || !display_actions.snapshot) return;
    DisplayPowerState state;
    if (!display_actions.snapshot(state)) return;
    enable(brightness_slider, state.ready); enable(dim_choice, state.ready); enable(off_choice, state.ready);
    const bool error = !state.ready || state.message.find("失败") != std::string::npos;
    lv_label_set_text(display_note, !state.ready ? tr("亮度控制不可用", "Display unavailable") : error ? state.message.c_str() : "");
    if (!state.ready || brightness_dragging) return;
    refreshing_display = true;
    display_settings = state.settings;
    lv_slider_set_value(brightness_slider, display_settings.brightness, LV_ANIM_OFF);
    char caption[24]; snprintf(caption, sizeof(caption), "%u%%", unsigned(display_settings.brightness));
    lv_label_set_text(brightness_caption, caption);
    for (unsigned i = 0; i < 4; ++i) if (dim_times[i] == display_settings.dim_seconds && lv_dropdown_get_selected(dim_choice) != i) lv_dropdown_set_selected(dim_choice, i);
    for (unsigned i = 0; i < 5; ++i) if (off_times[i] == display_settings.off_seconds && lv_dropdown_get_selected(off_choice) != i) lv_dropdown_set_selected(off_choice, i);
    refreshing_display = false;
}
void settings_tick(lv_timer_t *) { storage_status(nullptr); display_status(); battery_status_update(); }
void display_changed(lv_event_t *event) {
    if (refreshing_display) return;
    auto code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) { brightness_dragging = true; return; }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) brightness_dragging = false;
    else if (code != LV_EVENT_VALUE_CHANGED) return;
    display_settings.brightness = lv_slider_get_value(brightness_slider);
    display_settings.dim_seconds = dim_times[std::min<unsigned>(lv_dropdown_get_selected(dim_choice), 3)];
    display_settings.off_seconds = off_times[std::min<unsigned>(lv_dropdown_get_selected(off_choice), 4)];
    char caption[24]; snprintf(caption, sizeof(caption), "%u%%", unsigned(display_settings.brightness));
    lv_label_set_text(brightness_caption, caption);
    bool queued = display_actions.configure && display_actions.configure(display_settings);
    lv_label_set_text(display_note, queued ? "" : tr("设置未生效，请重试", "Please try again"));
}
lv_obj_t *display_dropdown(lv_obj_t *parent, const char *options, int x, int y, lv_event_cb_t changed = display_changed) {
    auto *dropdown = lv_dropdown_create(parent);
    lv_obj_set_pos(dropdown, x, y); lv_obj_set_size(dropdown, 210, 48);
    lv_dropdown_set_options(dropdown, options);
    lv_obj_set_style_bg_color(dropdown, lv_color_hex(control), 0);
    lv_obj_set_style_bg_color(dropdown, lv_color_hex(0x404040), LV_STATE_PRESSED);
    lv_obj_set_style_outline_width(dropdown, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_text_color(dropdown, lv_color_hex(foreground), 0);
    lv_obj_set_style_text_font(dropdown, body, 0);
    lv_obj_set_style_border_color(dropdown, lv_color_hex(border), 0);
    auto *list = lv_dropdown_get_list(dropdown);
    lv_obj_set_style_bg_color(list, lv_color_hex(panel), 0);
    lv_obj_set_style_text_color(list, lv_color_hex(foreground), 0);
    lv_obj_set_style_text_font(list, body, 0);
    lv_obj_set_style_bg_color(list, lv_color_hex(control), lv_style_selector_t(LV_PART_SELECTED) | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(list, lv_color_hex(control), lv_style_selector_t(LV_PART_SELECTED) | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(list, lv_color_hex(foreground), lv_style_selector_t(LV_PART_SELECTED) | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(list, lv_color_hex(foreground), lv_style_selector_t(LV_PART_SELECTED) | LV_STATE_PRESSED);
    scrollbar(list);
    lv_obj_add_event_cb(dropdown, changed, LV_EVENT_VALUE_CHANGED, nullptr);
    return dropdown;
}
void battery_status_update() {
    if (section != Section::Battery || !battery_choice) return;
    BatteryState state;
    const bool available = battery_actions.snapshot && battery_actions.snapshot(state) && state.available;
    char value[128];
    if (available && state.present && state.millivolts > 0)
        snprintf(value, sizeof(value), tr("电压  %d.%03d V", "Voltage  %d.%03d V"), state.millivolts / 1000, state.millivolts % 1000);
    else snprintf(value, sizeof(value), "%s", tr("电压  --", "Voltage  --"));
    lv_label_set_text(battery_voltage, value);
    if (available && state.present && state.percent >= 0)
        snprintf(value, sizeof(value), tr("电量  %d%%", "Battery  %d%%"), state.percent);
    else snprintf(value, sizeof(value), "%s", tr("电量  --", "Battery  --"));
    lv_label_set_text(battery_percent, value);
    const char *status = !available ? tr("读取不可用", "Unavailable") : !state.present ? tr("未连接电池", "No battery") :
        state.discharging ? tr("放电中", "Discharging") : state.charged ? tr("已充满", "Full") :
        state.charging ? (state.charge_stage == 0 ? tr("涓流充电", "Trickle charging") :
            state.charge_stage == 1 ? tr("预充电", "Precharging") : state.charge_stage == 2 ? tr("恒流充电", "CC charging") :
            state.charge_stage == 3 ? tr("恒压充电", "CV charging") : tr("充电中", "Charging")) : tr("未充电", "Not charging");
    snprintf(value, sizeof(value), "%s  %s", tr("状态", "Status"), status);
    lv_label_set_text(battery_status, value);
    lv_label_set_text(battery_usb, !available ? tr("外接电源  --", "USB power  --") : state.usb_power ?
        tr("外接电源  已连接", "USB power  Connected") : tr("外接电源  未连接", "USB power  Disconnected"));
    if (available && state.charge_milliamps >= 0)
        snprintf(value, sizeof(value), tr("目标电流  %d mA", "Target current  %d mA"), state.charge_milliamps);
    else snprintf(value, sizeof(value), "%s", tr("目标电流  --", "Target current  --"));
    lv_label_set_text(battery_current, value);
    if (available && state.input_limit_milliamps >= 0)
        snprintf(value, sizeof(value), tr("USB 限流  %d mA", "USB limit  %d mA"), state.input_limit_milliamps);
    else snprintf(value, sizeof(value), "%s", tr("USB 限流  --", "USB limit  --"));
    lv_label_set_text(battery_input, value);
    if (!battery_choice_dirty && available && !state.applying) {
        // 保留未知/超上限的真实读数；下拉框占位，不自动选择或写入新档位。
        unsigned index = 0;
        for (unsigned i = 0; i < sizeof(battery_charge_steps) / sizeof(int); ++i)
            if (battery_charge_steps[i] == state.charge_milliamps) index = i + 1;
        refreshing_battery = true;
        lv_dropdown_set_selected(battery_choice, index);
        refreshing_battery = false;
    }
    const unsigned choice = lv_dropdown_get_selected(battery_choice);
    const bool changed = choice > 0 && battery_charge_steps[choice - 1] != state.charge_milliamps;
    enable(battery_choice, available && state.present && !state.applying);
    enable(battery_apply, available && state.present && !state.applying && choice > 0 && (changed || !state.message.empty()));
    lv_label_set_text(lv_obj_get_child(battery_apply, 0), state.applying ? tr("应用中…", "Applying...") : tr("应用", "Apply"));
    const char *note = !available ? tr("电池信息读取失败", "Battery unavailable") : !state.message.empty() ? state.message.c_str() :
        state.thermal_limited ? tr("温度限制充电中", "Thermal regulation active") : state.input_limited ? tr("USB 输入限流中", "USB current limit active") :
        "";
    lv_label_set_text(battery_note, note);
}
void battery_changed(lv_event_t *) {
    if (refreshing_battery) return;
    battery_choice_dirty = true;
    battery_status_update();
}
void battery_apply_clicked(lv_event_t *) {
    const unsigned index = lv_dropdown_get_selected(battery_choice);
    if (index == 0 || index > sizeof(battery_charge_steps) / sizeof(int)) return;
    if (!battery_actions.configure || !battery_actions.configure(battery_charge_steps[index - 1])) {
        lv_label_set_text(battery_note, tr("设置未提交，请稍后重试", "Please retry shortly"));
        return;
    }
    battery_choice_dirty = false;
    battery_status_update();
}
void show_primary() {
    detail = Detail::None;
    lv_obj_add_flag(wifi_detail, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(clock_detail, LV_OBJ_FLAG_HIDDEN);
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
        lv_obj_add_flag(clock_detail, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(wifi_detail, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(clock_detail, LV_OBJ_FLAG_HIDDEN);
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
void inspect_clock(lv_event_t *event) {
    inspected_clock = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (inspected_clock >= clock_ui_style_count()) return;
    const auto &info = clock_ui_style_info(inspected_clock);
    lv_label_set_text(clock_detail_title, localized ? info.name_cn : info.name_en);
    lv_label_set_text(clock_detail_description, localized ? info.description_cn : info.description_en);
    lv_label_set_text(clock_choice_note, "");
    update_clock_choices(confirmed_style);
    open_detail(Detail::Clock);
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
    if (section == Section::Battery) { battery_choice_dirty = false; battery_status_update(); }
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
    if (!clock_apply) return;
    const bool current = clock_ui_style_info(inspected_clock).id == style;
    lv_label_set_text(lv_obj_get_child(clock_apply, 0), style_saving ? tr("应用中…", "Applying...") :
        current ? tr("使用中", "In use") : tr("使用此风格", "Use this style"));
    enable(clock_apply, !style_saving && !current);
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
    music_actions = services.music;
    display_actions = services.display;
    battery_actions = services.battery;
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
    const char *names_cn[] = {"Wi-Fi 设置", "时钟风格", "USB 文件", "显示与省电", "电池管理"};
    const char *names_en[] = {"Wi-Fi", "Clock style", "USB files", "Display", "Battery"};
    const AppIcon icons[] = {AppIcon::Wifi, AppIcon::Clock, AppIcon::Usb, AppIcon::Settings, AppIcon::Battery};
    auto *right_panel = card(settings_screen, 292, 82, 964, 342);
    lv_obj_set_style_clip_corner(right_panel, true, 0);
    for (int i = 0; i < section_count; ++i) {
        auto *row = lv_button_create(sidebar);
        side_rows[i] = row;
        lv_obj_set_pos(row, 12, 8 + i * 65); lv_obj_set_size(row, 216, 60);
        lv_obj_set_style_radius(row, 14, 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(panel), 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        side_icons[i] = app_icon_create(row, icons[i], 28);
        lv_obj_set_pos(side_icons[i], 14, 16);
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
    selection_note = text(wifi_detail, "", 28, 100, 900, body, muted);
    ip_address = text(wifi_detail, "IP: --", 28, 150, 900, body);
    connect_button = button(wifi_detail, tr("输入密码", "Enter password"), 28, 216, 252, 58, connect_selected, true);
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
    clock_detail = content_layer();
    button(clock_detail, tr(LV_SYMBOL_LEFT "  返回", LV_SYMBOL_LEFT "  Back"), 20, 14, 124, 52, back_to_primary);
    clock_detail_title = text(clock_detail, "", 168, 23, 756, body);
    clock_detail_description = text(clock_detail, "", 28, 108, 900, body, muted);
    lv_label_set_long_mode(clock_detail_description, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(clock_detail_description, 80);
    clock_apply = button(clock_detail, tr("使用此风格", "Use this style"), 28, 216, 252, 58, choose_clock_style, true);
    clock_choice_note = text(clock_detail, "", 28, 292, 900, body, muted);
    update_clock_choices(confirmed_style);

    auto *usb_page = sections[2];
    text(usb_page, tr("USB 文件", "USB files"), 24, 22, 840, body);
    storage_note = text(usb_page, "", 28, 108, 900, body, muted);
    usb_button = button(usb_page, tr("进入文件模式", "Enter file mode"), 28, 216, 300, 58, usb_mode, true);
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
    text(display_page, tr("自动降低亮度", "Dim after"), 28, 188, 410, body);
    dim_choice = display_dropdown(display_page, tr("关闭\n30秒\n1分钟\n3分钟", "Never\n30 seconds\n1 minute\n3 minutes"), 470, 176);
    text(display_page, tr("自动熄背光", "Backlight off"), 28, 264, 410, body);
    off_choice = display_dropdown(display_page, tr("关闭\n1分钟\n3分钟\n5分钟\n10分钟", "Never\n1 minute\n3 minutes\n5 minutes\n10 minutes"), 470, 252);
    lv_dropdown_set_dir(off_choice, LV_DIR_TOP);
    display_note = text(display_page, "", 28, 308, 900, body, muted);
    enable(brightness_slider, false); enable(dim_choice, false); enable(off_choice, false);

    auto *battery_page = sections[4];
    text(battery_page, tr("电池管理", "Battery"), 24, 22, 840, body);
    battery_voltage = text(battery_page, "", 28, 82, 442, body);
    battery_percent = text(battery_page, "", 492, 82, 442, body);
    battery_status = text(battery_page, "", 28, 134, 442, body);
    battery_usb = text(battery_page, "", 492, 134, 442, body);
    battery_current = text(battery_page, "", 28, 186, 442, body);
    battery_input = text(battery_page, "", 492, 186, 442, body);
    text(battery_page, tr("充电档位", "Charge level"), 28, 248, 220, body);
    std::string charge_options = tr("选择档位", "Select level");
    for (int current : battery_charge_steps) charge_options += "\n" + std::to_string(current) + " mA";
    battery_choice = display_dropdown(battery_page, charge_options.c_str(), 260, 236, battery_changed);
    lv_dropdown_set_dir(battery_choice, LV_DIR_TOP);
    lv_obj_set_style_max_height(lv_dropdown_get_list(battery_choice), 280, 0);
    battery_apply = button(battery_page, tr("应用", "Apply"), 700, 236, 224, 48, battery_apply_clicked, true);
    battery_note = text(battery_page, "", 28, 300, 900, body, muted);
    enable(battery_choice, false); enable(battery_apply, false);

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
    lv_obj_set_pos(keyboard, 24, 170); lv_obj_set_size(keyboard, 1232, 266);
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
