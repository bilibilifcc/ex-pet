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
lv_obj_t *clock_choice_note, *ip_address;
enum class Section { Wifi, Clock, Storage, Display };
Section section = Section::Wifi;
lv_obj_t *sections[4], *side_rows[4], *side_icons[4], *side_labels[4];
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
    auto *label = text(obj, value, 0, 0, width - 16, small, primary ? background : foreground);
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
    bool current = wifi.connected && wifi.ssid == selected.ssid;
    lv_label_set_text(selection_title, selected.ssid.empty() ?
                      tr("选择一个网络", "Select a network") : selected.ssid.c_str());
    std::string hint;
    if (selected.ssid.empty()) hint = tr("在左侧列表中选择附近的 Wi-Fi", "Choose a nearby Wi-Fi network from the list.");
    else if (!selected.supported) hint = tr("暂不支持此网络的认证方式", "This network authentication is not supported.");
    else if (current) hint = tr("已连接此网络", "Connected to this network");
    else hint = selected.secured ? tr("加密网络，连接时需要密码", "Secured network - password required") :
                                         tr("开放网络，无需密码", "Open network - no password required");
    lv_label_set_text(selection_note, hint.c_str());
    auto *caption = lv_obj_get_child(connect_button, 0);
    lv_label_set_text(caption, current ? tr("已连接", "Connected") :
                      selected.secured ? tr("输入密码并连接", "Enter password") : tr("连接网络", "Connect"));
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
    lv_label_set_text(scan_note, tr("正在搜寻附近网络…", "Searching for nearby networks..."));
}

void storage_status(lv_timer_t *) {
    if (!storage_note || !music_actions.snapshot || lv_screen_active() != settings_screen || section != Section::Storage) return;
    MusicSnapshot snapshot;
    if (!music_actions.snapshot(snapshot)) return;
    lv_label_set_text(lv_obj_get_child(usb_button, 0), snapshot.usb_mode ?
        tr("退出 USB 文件模式", "Exit USB mode") : tr("USB 文件模式", "USB files"));
    if (usb_requested && !snapshot.message.empty()) lv_label_set_text(storage_note, snapshot.message.c_str());
    else lv_label_set_text(storage_note, snapshot.storage_ready ? "SD 卡：本地音乐模式" : "SD 卡不可用或正在 USB 文件模式");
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
    lv_label_set_text(display_note, state.ready ? state.message.c_str() : tr("亮度控制尚未就绪", "Display control is unavailable"));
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
void settings_tick(lv_timer_t *) { storage_status(nullptr); display_status(); }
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
    lv_label_set_text(display_note, queued ? tr("正在保存…", "Saving...") : tr("设置未生效，请稍后重试", "Please try again"));
}
lv_obj_t *display_dropdown(lv_obj_t *parent, const char *options, int x, int y) {
    auto *dropdown = lv_dropdown_create(parent);
    lv_obj_set_pos(dropdown, x, y); lv_obj_set_size(dropdown, 210, 48);
    lv_dropdown_set_options(dropdown, options);
    lv_obj_set_style_bg_color(dropdown, lv_color_hex(control), 0);
    lv_obj_set_style_bg_color(dropdown, lv_color_hex(0x404040), LV_STATE_PRESSED);
    lv_obj_set_style_outline_width(dropdown, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_text_color(dropdown, lv_color_hex(foreground), 0);
    lv_obj_set_style_text_font(dropdown, small, 0);
    lv_obj_set_style_border_color(dropdown, lv_color_hex(border), 0);
    auto *list = lv_dropdown_get_list(dropdown);
    lv_obj_set_style_bg_color(list, lv_color_hex(panel), 0);
    lv_obj_set_style_text_color(list, lv_color_hex(foreground), 0);
    lv_obj_set_style_text_font(list, small, 0);
    lv_obj_set_style_bg_color(list, lv_color_hex(control), lv_style_selector_t(LV_PART_SELECTED) | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(list, lv_color_hex(control), lv_style_selector_t(LV_PART_SELECTED) | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(list, lv_color_hex(foreground), lv_style_selector_t(LV_PART_SELECTED) | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(list, lv_color_hex(foreground), lv_style_selector_t(LV_PART_SELECTED) | LV_STATE_PRESSED);
    scrollbar(list);
    lv_obj_add_event_cb(dropdown, display_changed, LV_EVENT_VALUE_CHANGED, nullptr);
    return dropdown;
}
void show_section(Section next, bool request_scan = true) {
    section = next;
    for (int i = 0; i < 4; ++i) {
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
    if (request_scan && section == Section::Wifi && wifi.available && !wifi.connecting && !wifi.scanning) scan(nullptr);
}
void choose_section(lv_event_t *event) {
    auto next = static_cast<Section>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (next != section) show_section(next);
}

void update_clock_choices(ClockStyle style) {
    for (size_t i = 0; i < clock_choices.size(); ++i) {
        auto *choice = clock_choices[i];
        const auto &info = clock_ui_style_info(i);
        lv_obj_set_style_bg_color(choice, lv_color_hex(info.id == style ? accent : control), 0);
        lv_obj_set_style_bg_color(choice, lv_color_hex(info.id == style ? 0xCCCCCC : 0x404040), LV_STATE_PRESSED);
        lv_obj_set_style_text_color(lv_obj_get_child(choice, 0), lv_color_hex(info.id == style ? background : foreground), 0);
        enable(choice, !style_saving);
    }
}

void choose_clock_style(lv_event_t *event) {
    if (style_saving) return;
    size_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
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
    lv_label_set_text(clock_choice_note, tr("正在保存时钟风格…", "Saving clock style..."));
}

void choose_network(lv_event_t *event) {
    size_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (index >= wifi.networks.size()) return;
    selected = wifi.networks[index];
    update_selection();
}

void render_networks() {
    lv_obj_clean(network_list);
    int y = 0;
    for (size_t i = 0; i < wifi.networks.size(); ++i) {
        const auto &network = wifi.networks[i];
        auto *row = lv_button_create(network_list);
        lv_obj_set_pos(row, 0, y);
        int row_height = body->line_height + small->line_height + 18;
        lv_obj_set_size(row, 356, row_height);
        lv_obj_set_style_radius(row, 12, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(wifi.connected && wifi.ssid == network.ssid ? monochrome::selected : control), 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x404040), LV_STATE_PRESSED);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        text(row, network.ssid.c_str(), 14, 7, 328, body);
        char info[96];
        snprintf(info, sizeof(info), "%s  /  %d dBm", network.secured ? tr("加密", "Secured") : tr("开放", "Open"), network.rssi);
        text(row, info, 14, body->line_height + 10, 328, small, muted);
        lv_obj_add_event_cb(row, choose_network, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));
        y += row_height + 10;
    }
    if (wifi.networks.empty()) {
        text(network_list, tr("尚未发现网络，点击搜寻重试", "No networks found. Tap Search to retry."),
             14, 28, 328, small, muted);
    }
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
    const char *names_cn[] = {"Wi-Fi 设置", "时钟风格", "USB 文件", "显示与省电"};
    const char *names_en[] = {"Wi-Fi", "Clock style", "USB files", "Display"};
    const AppIcon icons[] = {AppIcon::Wifi, AppIcon::Clock, AppIcon::Usb, AppIcon::Settings};
    for (int i = 0; i < 4; ++i) {
        auto *row = lv_button_create(sidebar);
        side_rows[i] = row;
        lv_obj_set_pos(row, 12, 14 + i * 78); lv_obj_set_size(row, 216, 64);
        lv_obj_set_style_radius(row, 14, 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(panel), 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        side_icons[i] = app_icon_create(row, icons[i], 28);
        lv_obj_set_pos(side_icons[i], 14, 18);
        side_labels[i] = text(row, localized ? names_cn[i] : names_en[i], 56, 0, 150, small);
        lv_obj_align(side_labels[i], LV_ALIGN_LEFT_MID, 56, 0);
        lv_obj_add_event_cb(row, choose_section, LV_EVENT_CLICKED, reinterpret_cast<void *>(uintptr_t(i)));
        sections[i] = lv_obj_create(settings_screen);
        lv_obj_remove_style_all(sections[i]);
        lv_obj_set_pos(sections[i], 292, 82); lv_obj_set_size(sections[i], 964, 342);
        lv_obj_remove_flag(sections[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(sections[i], LV_OBJ_FLAG_SCROLLABLE);
    }
    auto *wifi_page = sections[0];
    text(wifi_page, tr("Wi-Fi 设置", "Wi-Fi settings"), 0, 3, 400, body);
    ip_address = text(wifi_page, "IP: --", 432, 6, 532, small, muted);
    lv_obj_set_style_text_align(ip_address, LV_TEXT_ALIGN_RIGHT, 0);
    auto *list_panel = card(wifi_page, 0, 52, 400, 254);
    text(list_panel, tr("附近网络", "Networks"), 18, 14, 210, body);
    scan_button = button(list_panel, tr("搜寻", "Search"), 274, 8, 108, 44, scan, true);
    network_list = lv_obj_create(list_panel);
    lv_obj_remove_style_all(network_list);
    lv_obj_set_pos(network_list, 16, 66); lv_obj_set_size(network_list, 368, 176);
    lv_obj_set_scroll_dir(network_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(network_list, LV_SCROLLBAR_MODE_AUTO);
    scrollbar(network_list);
    auto *details = card(wifi_page, 416, 52, 548, 254);
    selection_title = text(details, tr("选择一个网络", "Select a network"), 22, 20, 500, body);
    selection_note = text(details, "", 22, 66, 500, small, muted);
    lv_label_set_long_mode(selection_note, LV_LABEL_LONG_WRAP); lv_obj_set_height(selection_note, 54);
    connect_button = button(details, tr("输入密码并连接", "Enter password"), 22, 130, 260, 52, connect_selected, true);
    scan_note = text(details, tr("点击搜寻，查看附近网络", "Search for nearby Wi-Fi."), 22, 204, 500, small, muted);
    settings_status = text(wifi_page, "", 0, 314, 964, small, muted);

    auto *clock_page = sections[1];
    text(clock_page, tr("时钟风格", "Clock style"), 0, 3, 700, body);
    auto *style_panel = card(clock_page, 0, 52, 400, 254);
    for (size_t i = 0; i < clock_ui_style_count(); ++i) {
        const auto &info = clock_ui_style_info(i);
        auto *choice = button(style_panel, localized ? info.name_cn : info.name_en, 18, 18 + int(i) * 76, 364, 58, nullptr);
        lv_obj_add_event_cb(choice, choose_clock_style, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));
        clock_choices.push_back(choice);
    }
    auto *clock_details = card(clock_page, 416, 52, 548, 254);
    auto *help = text(clock_details, tr("风格即时生效，重启后保留。\n\n联网后自动校时（UTC+8）。\n\n辉光管单击触发世界线变动。", "Styles apply immediately and survive restarts.\n\nNetwork time uses UTC+8.\n\nTap Nixie for a worldline shift."), 24, 24, 500, small, muted);
    lv_label_set_long_mode(help, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(help, 212);
    clock_choice_note = text(clock_page, tr("已保存当前风格", "Current style saved"), 0, 314, 964, small, muted);
    update_clock_choices(confirmed_style);

    auto *usb_page = sections[2];
    text(usb_page, tr("USB 文件", "USB files"), 0, 3, 700, body);
    auto *storage_panel = card(usb_page, 0, 52, 964, 254);
    text(storage_panel, tr("管理内存卡中的文件", "Manage SD card files"), 24, 24, 590, body);
    auto *storage_help = text(storage_panel, tr("进入后将停止音乐播放，由电脑独占读写内存卡。\n复制完成后请先在电脑安全弹出，再退出此模式。", "Music stops while your computer owns the SD card.\nSafely eject it on the computer before exiting this mode."), 24, 82, 900, small, muted);
    lv_label_set_long_mode(storage_help, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(storage_help, 78);
    usb_button = button(storage_panel, tr("USB 文件模式", "USB files"), 660, 18, 280, 52, usb_mode, true);
    storage_note = text(storage_panel, "", 24, 190, 916, small, muted);
    storage_timer = lv_timer_create(settings_tick, 500, nullptr);
    lv_timer_pause(storage_timer);

    auto *display_page = sections[3];
    text(display_page, tr("显示与省电", "Display"), 0, 3, 700, body);
    auto *display_panel = card(display_page, 0, 52, 964, 254);
    text(display_panel, tr("屏幕亮度", "Brightness"), 24, 18, 300, body);
    brightness_caption = text(display_panel, "100%", 802, 20, 132, small);
    lv_obj_set_style_text_align(brightness_caption, LV_TEXT_ALIGN_RIGHT, 0);
    brightness_slider = lv_slider_create(display_panel);
    lv_obj_set_pos(brightness_slider, 34, 78); lv_obj_set_size(brightness_slider, 890, 8);
    lv_slider_set_range(brightness_slider, 10, 100);
    lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(control), LV_PART_MAIN);
    lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(accent), LV_PART_KNOB);
    lv_obj_add_event_cb(brightness_slider, display_changed, LV_EVENT_ALL, nullptr);
    text(display_panel, tr("无操作后降低亮度", "Dim after inactivity"), 24, 126, 370, small);
    dim_choice = display_dropdown(display_panel, tr("关闭\n30秒\n1分钟\n3分钟", "Never\n30 seconds\n1 minute\n3 minutes"), 426, 114);
    text(display_panel, tr("无操作后熄背光", "Backlight off after"), 24, 196, 370, small);
    off_choice = display_dropdown(display_panel, tr("关闭\n1分钟\n3分钟\n5分钟\n10分钟", "Never\n1 minute\n3 minutes\n5 minutes\n10 minutes"), 426, 184);
    lv_dropdown_set_dir(off_choice, LV_DIR_TOP);
    text(display_panel, tr("触摸恢复亮度", "Touch to wake"), 668, 196, 266, small, muted);
    display_note = text(display_page, "", 0, 314, 964, small, muted);
    enable(brightness_slider, false); enable(dim_choice, false); enable(off_choice, false);

    password_screen = monochrome::screen(small);
    button(password_screen, tr("取消", "Cancel"), 24, 14, 120, 46, cancel_password);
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

    LV_ASSERT(app_manager_bind_page("settings", password_screen, true, [] { cancel_password(nullptr); }));
    show_section(Section::Wifi, false);
    settings_app_update_wifi(wifi);
    return settings_screen;
}

void settings_app_enter() {
    if (lv_screen_active() != settings_screen) return;
    lv_timer_resume(storage_timer);
    settings_tick(nullptr);
    if (section == Section::Wifi && wifi.available && !wifi.connecting && !wifi.scanning) scan(nullptr);
}

void settings_app_leave() { if (storage_timer) lv_timer_pause(storage_timer); }

void settings_app_update_wifi(const AppWifiState &state) {
    bool connection_changed = wifi.connected != state.connected || wifi.ssid != state.ssid;
    wifi = state;
    if (!settings_screen) return;
    std::string message = wifi.message;
    if (!localized) {
        message = wifi.connected ? "Wi-Fi connected: " + wifi.ip : wifi.connecting ? "Connecting to Wi-Fi..." :
            wifi.available ? "Choose a Wi-Fi network in Settings" : "Wi-Fi unavailable";
    }
    lv_label_set_text(settings_status, message.c_str());
    const std::string ip = "IP: " + (wifi.connected && !wifi.ip.empty() ? wifi.ip : "--");
    lv_label_set_text(ip_address, ip.c_str());
    enable(scan_button, wifi.available && !wifi.scanning && !wifi.connecting);
    lv_label_set_text(scan_note, wifi.scanning ? tr("正在搜寻附近网络…", "Searching for networks...") :
        tr("连接成功后会记住网络，下次开机自动连接", "Successful connections are saved for the next startup."));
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
    lv_label_set_text(clock_choice_note, success ? tr("已保存，重启后保留此风格", "Saved for the next startup") :
        tr("保存失败，已恢复原风格，请重试", "Save failed. Previous style restored; please retry."));
}
