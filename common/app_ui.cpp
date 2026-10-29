#include "app_ui.h"
#include "lyrics_ui.h"
#include "wifi_settings.h"
#include "music_ui.h"
#include <cstdio>

namespace {
constexpr uint32_t background = 0x101A21, panel = 0x1A2C34, accent = 0x82E4B0;
constexpr uint32_t foreground = 0xD9E7E2, muted = 0x8FAAA2, border = 0x294048;
lv_obj_t *home, *settings_screen, *password_screen, *lyrics;
lv_obj_t *home_status, *settings_status, *network_list, *scan_button, *scan_note;
lv_obj_t *selection_title, *selection_note, *connect_button, *password_area, *keyboard, *password_error;
lv_obj_t *show_password;
lv_obj_t *battery_fill, *battery_caption;
lv_obj_t *clock_settings, *clock_choice_note;
lv_obj_t *storage_note;
lv_obj_t *usb_button;
bool usb_requested;
std::vector<lv_obj_t *> clock_choices;
ClockUiConfig clock_config;
ClockStyle confirmed_style, pending_style;
bool style_saving;
const lv_font_t *small, *body, *title;
bool localized, can_open_lyrics;
AppWifiActions actions;
MusicActions music_actions;
AppWifiState wifi;
AppWifiNetwork selected;
uint32_t list_revision = UINT32_MAX;

const char *tr(const char *cn, const char *en) { return localized ? cn : en; }

lv_obj_t *text(lv_obj_t *parent, const char *value, int x, int y, int width,
               const lv_font_t *font, uint32_t color = foreground) {
    auto *label = lv_label_create(parent);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, width);
    lv_label_set_text(label, value);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

lv_obj_t *screen() {
    auto *obj = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(obj, lv_color_hex(background), 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(foreground), 0);
    lv_obj_set_style_text_font(obj, small, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

lv_obj_t *card(lv_obj_t *parent, int x, int y, int width, int height) {
    auto *obj = lv_obj_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, height);
    lv_obj_set_style_bg_color(obj, lv_color_hex(panel), 0);
    lv_obj_set_style_radius(obj, 20, 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(border), 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

lv_obj_t *button(lv_obj_t *parent, const char *value, int x, int y, int width, int height,
                 lv_event_cb_t clicked, bool primary = false) {
    auto *obj = lv_button_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, height);
    lv_obj_set_style_radius(obj, 12, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(primary ? accent : 0x223941), 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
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

void long_press_exit(lv_event_t *event) {
    auto *active = lv_screen_active();
    // 密码键盘保留长按退格等操作；首页也不响应退出手势。
    if (active != lyrics && active != settings_screen && active != clock_settings && active != clock_ui_screen() && active != music_ui_screen()) return;
    auto *indev = static_cast<lv_indev_t *>(lv_event_get_user_data(event));
    if (lv_indev_get_press_moved(indev)) return;
    // 等待松手，避免这次长按在首页继续触发点击。
    lv_indev_wait_release(indev);
    lv_screen_load(home);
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

void open_settings(lv_event_t *) {
    lv_screen_load(settings_screen);
    if (wifi.available && !wifi.connecting && !wifi.scanning) scan(nullptr);
}

void open_lyrics(lv_event_t *) {
    if (can_open_lyrics) lv_screen_load(lyrics);
}

void open_clock(lv_event_t *) { clock_ui_open(); }
void open_music(lv_event_t *) { music_ui_open(); }
void storage_status(lv_timer_t *) {
    if (!storage_note || !music_actions.snapshot || lv_screen_active() != settings_screen) return;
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
    lv_msgbox_add_close_button(dialog);
    auto *confirm = lv_msgbox_add_footer_button(dialog, exiting ? "退出并重启" : "进入 USB 文件模式");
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
void open_clock_settings(lv_event_t *) { lv_screen_load(clock_settings); }
void open_wifi_settings(lv_event_t *) { lv_screen_load(settings_screen); }

void update_clock_choices(ClockStyle style) {
    for (size_t i = 0; i < clock_choices.size(); ++i) {
        auto *choice = clock_choices[i];
        const auto &info = clock_ui_style_info(i);
        lv_obj_set_style_bg_color(choice, lv_color_hex(info.id == style ? accent : 0x223941), 0);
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
    clock_ui_set_style(style);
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
        lv_obj_set_size(row, 450, row_height);
        lv_obj_set_style_radius(row, 12, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(wifi.connected && wifi.ssid == network.ssid ? 0x29433F : 0x223941), 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        text(row, network.ssid.c_str(), 14, 7, 420, body);
        char info[96];
        snprintf(info, sizeof(info), "%s  /  %d dBm", network.secured ? tr("加密", "Secured") : tr("开放", "Open"), network.rssi);
        text(row, info, 14, body->line_height + 10, 420, small, muted);
        lv_obj_add_event_cb(row, choose_network, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));
        y += row_height + 10;
    }
    if (wifi.networks.empty()) {
        text(network_list, tr("尚未发现网络，点击搜寻重试", "No networks found. Tap Search to retry."),
             14, 28, 420, small, muted);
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

void app_ui_create(lv_obj_t *lyrics_screen, bool lyrics_ready, AppWifiActions callbacks, const ClockUiConfig &clock, MusicActions music) {
    music_actions = music;
    music_ui_create(music);
    lyrics = lyrics_screen;
    can_open_lyrics = lyrics_ready;
    actions = callbacks;
    clock_config = clock;
    confirmed_style = clock.initial;
    localized = lyrics_ui_small_font() != nullptr;
    small = localized ? lyrics_ui_small_font() : LV_FONT_DEFAULT;
    body = localized ? lyrics_ui_body_font() : LV_FONT_DEFAULT;
    title = localized ? lyrics_ui_title_font() : LV_FONT_DEFAULT;

    home = screen();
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
    clock_ui_create(clock);
    auto *settings_card = card(home, 40, 128, 282, 256);
    lv_obj_add_flag(settings_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(settings_card, open_settings, LV_EVENT_CLICKED, nullptr);
    auto *settings_icon = card(settings_card, 28, 28, 72, 72);
    lv_obj_set_style_bg_color(settings_icon, lv_color_hex(0x29433F), 0);
    auto *icon = text(settings_icon, tr("设", "W"), 0, 0, 70, title, accent);
    lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0); lv_obj_center(icon);
    text(settings_card, tr("设置", "Settings"), 28, 124, 226, title);
    text(settings_card, tr("Wi-Fi / 时钟 / USB", "Wi-Fi / Clock / USB"), 30, 188, 224, small, muted);

    auto *lyrics_card = card(home, 346, 128, 282, 256);
    lv_obj_add_flag(lyrics_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(lyrics_card, open_lyrics, LV_EVENT_CLICKED, nullptr);
    auto *lyrics_icon = card(lyrics_card, 28, 28, 72, 72);
    lv_obj_set_style_bg_color(lyrics_icon, lv_color_hex(0x29433F), 0);
    icon = text(lyrics_icon, tr("词", "L"), 0, 0, 70, title, accent);
    lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0); lv_obj_center(icon);
    text(lyrics_card, tr("歌词", "Lyrics"), 28, 124, 226, title);
    text(lyrics_card, lyrics_ready ? tr("上位机实时同步", "Live lyrics") :
         tr("请复制字体后重启", "Copy fonts and restart"), 30, 188, 224, small, muted);

    auto *clock_card = card(home, 958, 128, 282, 256);
    lv_obj_add_flag(clock_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(clock_card, open_clock, LV_EVENT_CLICKED, nullptr);
    auto *clock_icon = card(clock_card, 28, 28, 72, 72);
    lv_obj_set_style_bg_color(clock_icon, lv_color_hex(0x29433F), 0);
    icon = text(clock_icon, tr("时", "C"), 0, 0, 70, title, accent);
    lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0); lv_obj_center(icon);
    text(clock_card, tr("时钟", "Clock"), 28, 124, 226, title);
    text(clock_card, tr("自动校时 / 多种风格", "Network time / Styles"), 30, 188, 224, small, muted);

    auto *music_card = card(home, 652, 128, 282, 256);
    lv_obj_add_flag(music_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(music_card, open_music, LV_EVENT_CLICKED, nullptr);
    auto *music_icon = card(music_card, 28, 28, 72, 72);
    lv_obj_set_style_bg_color(music_icon, lv_color_hex(0x29433F), 0);
    icon = text(music_icon, tr("音", "M"), 0, 0, 70, title, accent);
    lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0); lv_obj_center(icon);
    text(music_card, tr("音乐", "Music"), 28, 124, 226, title);
    text(music_card, tr("本地播放 / 歌词 / 频谱", "Player / Lyrics / FFT"), 30, 188, 224, small, muted);

    settings_screen = screen();
    lv_obj_add_flag(settings_screen, LV_OBJ_FLAG_CLICKABLE);
    text(settings_screen, tr("设置 / Wi-Fi", "Settings / Wi-Fi"), 28, 21, 700, body);
    usb_button = button(settings_screen, tr("USB 文件模式", "USB files"), 826, 18, 214, 48, usb_mode);
    button(settings_screen, tr("时钟风格", "Clock style"), 1060, 18, 196, 48, open_clock_settings);
    auto *list_panel = card(settings_screen, 24, 86, 490, 316);
    text(list_panel, tr("附近网络", "Nearby networks"), 18, 16, 300, body);
    scan_button = button(list_panel, tr("搜寻", "Search"), 358, 10, 110, 46, scan, true);
    network_list = lv_obj_create(list_panel);
    lv_obj_remove_style_all(network_list);
    lv_obj_set_pos(network_list, 16, 68); lv_obj_set_size(network_list, 458, 232);
    lv_obj_set_scroll_dir(network_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(network_list, LV_SCROLLBAR_MODE_AUTO);
    auto *details = card(settings_screen, 538, 86, 718, 316);
    selection_title = text(details, tr("选择一个网络", "Select a network"), 26, 24, 662, body);
    selection_note = text(details, "", 28, 76, 658, small, muted);
    connect_button = button(details, tr("输入密码并连接", "Enter password"), 28, 128, 250, 58, connect_selected, true);
    scan_note = text(details, tr("点击搜寻，查看附近可用的 Wi-Fi", "Tap Search to find available Wi-Fi networks."), 28, 210, 658, small, muted);
    storage_note = text(details, "", 28, 266, 658, small, muted);
    lv_timer_create(storage_status, 500, nullptr);
    settings_status = text(settings_screen, "", 28, 418, 1220, small, muted);

    clock_settings = screen();
    lv_obj_add_flag(clock_settings, LV_OBJ_FLAG_CLICKABLE);
    text(clock_settings, tr("设置 / 时钟", "Settings / Clock"), 28, 21, 700, body);
    button(clock_settings, "Wi-Fi", 1060, 18, 196, 48, open_wifi_settings);
    auto *style_panel = card(clock_settings, 24, 86, 580, 316);
    text(style_panel, tr("时钟风格", "Clock style"), 24, 18, 530, body);
    for (size_t i = 0; i < clock_ui_style_count(); ++i) {
        const auto &info = clock_ui_style_info(i);
        auto *choice = button(style_panel, localized ? info.name_cn : info.name_en, 24, 64 + int(i) * 80, 532, 64, nullptr);
        lv_obj_add_event_cb(choice, choose_clock_style, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));
        clock_choices.push_back(choice);
    }
    auto *clock_details = card(clock_settings, 628, 86, 628, 316);
    text(clock_details, tr("自动记住你的选择", "Your selection is remembered"), 26, 28, 574, body);
    auto *clock_help = text(clock_details, tr("风格即时生效，重启后保留。\n\n联网后自动校时，使用 UTC+8。\n\n首次校时前显示等待提示。\n\n辉光管单击触发世界线变动。", "Styles apply immediately and survive restarts.\n\nNetwork time uses UTC+8.\n\nThe clock waits for its first time sync.\n\nTap Nixie for a worldline shift."), 26, 86, 574, small, muted);
    lv_label_set_long_mode(clock_help, LV_LABEL_LONG_WRAP);
    clock_choice_note = text(clock_settings, tr("已选择并保存当前风格", "Current style selected"), 28, 418, 1220, small, muted);
    update_clock_choices(confirmed_style);

    password_screen = screen();
    button(password_screen, tr("取消", "Cancel"), 24, 14, 120, 46, cancel_password);
    auto *password_heading = text(password_screen, "", 170, 20, 1060, body);
    lv_obj_set_user_data(password_screen, password_heading);
    password_error = text(password_screen, "", 32, 66, 1190, small, 0xE4BC7A);
    password_area = lv_textarea_create(password_screen);
    lv_obj_set_pos(password_area, 32, 99); lv_obj_set_size(password_area, 998, 54);
    lv_textarea_set_one_line(password_area, true);
    lv_textarea_set_max_length(password_area, 64);
    lv_textarea_set_password_mode(password_area, true);
    lv_textarea_set_password_show_time(password_area, 0);
    lv_textarea_set_placeholder_text(password_area, tr("输入 Wi-Fi 密码", "Enter Wi-Fi password"));
    lv_obj_set_style_text_font(password_area, body, 0);
    lv_obj_set_style_bg_color(password_area, lv_color_hex(panel), 0);
    lv_obj_set_style_text_color(password_area, lv_color_hex(foreground), 0);
    lv_obj_set_style_border_color(password_area, lv_color_hex(accent), LV_STATE_FOCUSED);
    show_password = lv_checkbox_create(password_screen);
    lv_obj_set_pos(show_password, 1060, 113);
    lv_checkbox_set_text(show_password, tr("显示密码", "Show"));
    lv_obj_set_style_text_font(show_password, small, 0);
    lv_obj_add_event_cb(show_password, toggle_password, LV_EVENT_VALUE_CHANGED, nullptr);
    keyboard = lv_keyboard_create(password_screen);
    lv_obj_set_pos(keyboard, 24, 170); lv_obj_set_size(keyboard, 1232, 266);
    lv_keyboard_set_textarea(keyboard, password_area);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(background), 0);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(0x223941), LV_PART_ITEMS);
    lv_obj_set_style_text_color(keyboard, lv_color_hex(foreground), LV_PART_ITEMS);
    lv_obj_set_style_text_font(keyboard, body, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(accent), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(keyboard, lv_color_hex(background), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_add_event_cb(keyboard, keyboard_event, LV_EVENT_ALL, nullptr);

    lv_obj_add_flag(lyrics, LV_OBJ_FLAG_CLICKABLE);
    for (auto *indev = lv_indev_get_next(nullptr); indev; indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) continue;
        lv_indev_set_long_press_time(indev, 800);
        lv_indev_add_event_cb(indev, long_press_exit, LV_EVENT_LONG_PRESSED, indev);
    }
    update_selection();
    render_networks();
    lv_screen_load(home);
}

void app_ui_update_wifi(const AppWifiState &state) {
    if (!home) return;
    bool connection_changed = wifi.connected != state.connected || wifi.ssid != state.ssid;
    wifi = state;
    std::string message = wifi.message;
    if (!localized) {
        message = wifi.connected ? "Wi-Fi connected: " + wifi.ip : wifi.connecting ? "Connecting to Wi-Fi..." :
            wifi.available ? "Choose a Wi-Fi network in Settings" : "Wi-Fi unavailable";
    }
    lv_label_set_text(settings_status, message.c_str());
    std::string summary = wifi.connected ? "Wi-Fi  /  " + wifi.ip :
        wifi.connecting ? tr("Wi-Fi 连接中…", "Connecting to Wi-Fi...") : tr("Wi-Fi 未连接", "Wi-Fi disconnected");
    lv_label_set_text(home_status, summary.c_str());
    enable(scan_button, wifi.available && !wifi.scanning && !wifi.connecting);
    lv_label_set_text(scan_note, wifi.scanning ? tr("正在搜寻附近网络…", "Searching for networks...") :
        tr("连接成功后会记住网络，下次开机自动连接", "Successful connections are saved for the next startup."));
    if (list_revision != wifi.revision || connection_changed) {
        list_revision = wifi.revision;
        render_networks();
    }
    update_selection();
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
    if (!clock_choice_note || !style_saving || style != pending_style) return;
    style_saving = false;
    if (success) confirmed_style = style;
    else clock_ui_set_style(confirmed_style);
    update_clock_choices(confirmed_style);
    lv_label_set_text(clock_choice_note, success ? tr("已保存，重启后保留此风格", "Saved for the next startup") :
        tr("保存失败，已恢复原风格，请重试", "Save failed. Previous style restored; please retry."));
}
