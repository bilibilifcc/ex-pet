#include "clock_ui.h"
#include "lyrics_ui.h"
#include <cstdio>
#include <ctime>

namespace {
constexpr uint32_t bg = 0x101A21, fg = 0xD9E7E2, accent = 0x82E4B0, muted = 0x8FAAA2;
lv_obj_t *root, *content, *date_label, *seconds_label, *time_label;
lv_obj_t *segments[4][7];
lv_obj_t *nixie_digits[6], *nixie_dots[2], *nixie_notice;
int nixie_values[6];
const lv_font_t *small_font, *body_font, *number_font, *seconds_font;
bool localized;
ClockUiConfig source;
ClockStyle selected;
time_t last_second = -1;
bool last_ready;

const char *tr(const char *cn, const char *en) { return localized ? cn : en; }

lv_obj_t *label(const char *value, int x, int y, int width, const lv_font_t *font, uint32_t color = fg) {
    auto *obj = lv_label_create(content);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_width(obj, width);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_CLIP);
    lv_label_set_text(obj, value);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    return obj;
}

lv_obj_t *shape(int x, int y, int width, int height, uint32_t color, int radius) {
    auto *obj = lv_obj_create(content);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, height);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_radius(obj, radius, 0);
    return obj;
}

void build_minimal() {
    label("TICK / CLOCK", 48, 32, 650, small_font, muted);
    time_label = label("--:--", 68, 118, 780, number_font);
    seconds_label = label("--", 788, 252, 130, seconds_font, accent);
    shape(934, 144, 1, 164, 0x294048, 0);
    date_label = label("", 974, 154, 280, body_font, muted);
}

void render_minimal(const tm &local, bool ready) {
    char text[24];
    if (ready) snprintf(text, sizeof(text), "%02d:%02d", local.tm_hour, local.tm_min);
    else snprintf(text, sizeof(text), "--:--");
    lv_label_set_text(time_label, text);
}

void build_digital() {
    label("TICK / DIGITAL", 48, 32, 650, small_font, muted);
    const int x[] = {290, 458, 682, 850};
    // a,b,c,d,e,f,g：两条竖段间的空隙防止相邻笔画粘连。
    const int geometry[7][4] = {{17,0,106,14},{126,17,14,94},{126,127,14,94},
        {17,224,106,14},{0,127,14,94},{0,17,14,94},{17,112,106,14}};
    for (int digit = 0; digit < 4; ++digit)
        for (int part = 0; part < 7; ++part)
            segments[digit][part] = shape(x[digit] + geometry[part][0], 108 + geometry[part][1],
                geometry[part][2], geometry[part][3], 0x223941, 5);
    shape(633, 174, 14, 14, accent, 4);
    shape(633, 264, 14, 14, accent, 4);
    date_label = label("", 80, 380, 850, body_font, muted);
    seconds_label = label("-- SEC", 1030, 380, 190, body_font, accent);
    lv_obj_set_style_text_align(seconds_label, LV_TEXT_ALIGN_RIGHT, 0);
}

void render_digital(const tm &local, bool ready) {
    static const uint8_t masks[] = {0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F};
    int values[] = {local.tm_hour / 10, local.tm_hour % 10, local.tm_min / 10, local.tm_min % 10};
    for (int digit = 0; digit < 4; ++digit) {
        uint8_t mask = ready ? masks[values[digit]] : 0x40;
        for (int part = 0; part < 7; ++part)
            lv_obj_set_style_bg_color(segments[digit][part], lv_color_hex(mask & (1 << part) ? accent : 0x223941), 0);
    }
}

void build_nixie() {
    if (!source.nixie) {
        nixie_notice = label(tr("辉光管素材未就绪\n请复制内存卡 clocks 目录后重启", "Nixie assets missing\nCopy the clocks folder to SD, then restart"), 240, 188, 800, body_font, muted);
        lv_obj_set_style_text_align(nixie_notice, LV_TEXT_ALIGN_CENTER, 0);
        return;
    }
    // 与确认稿相同：六根玻璃管，无底座、标题、日期或额外状态。
    const int positions[] = {114, 264, 496, 646, 878, 1028};
    for (int i = 0; i < 6; ++i) {
        nixie_digits[i] = lv_image_create(content);
        lv_obj_set_pos(nixie_digits[i], positions[i], 25);
        lv_image_set_src(nixie_digits[i], &source.nixie->digits[0]);
        lv_obj_add_flag(nixie_digits[i], LV_OBJ_FLAG_HIDDEN);
        nixie_values[i] = -1;
    }
    for (int i = 0; i < 2; ++i) {
        nixie_dots[i] = lv_image_create(content);
        lv_obj_set_pos(nixie_dots[i], i == 0 ? 439 : 821, 320);
        lv_image_set_src(nixie_dots[i], &source.nixie->dot);
        lv_obj_add_flag(nixie_dots[i], LV_OBJ_FLAG_HIDDEN);
    }
    nixie_notice = label(tr("等待联网校时", "Waiting for network time"), 240, 208, 800, body_font, muted);
    lv_obj_set_style_text_align(nixie_notice, LV_TEXT_ALIGN_CENTER, 0);
}

void render_nixie(const tm &local, bool ready) {
    if (!source.nixie) return;
    if (ready) lv_obj_add_flag(nixie_notice, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(nixie_notice, LV_OBJ_FLAG_HIDDEN);
    int values[] = {local.tm_hour / 10, local.tm_hour % 10, local.tm_min / 10, local.tm_min % 10, local.tm_sec / 10, local.tm_sec % 10};
    for (int i = 0; i < 6; ++i) {
        if (!ready) lv_obj_add_flag(nixie_digits[i], LV_OBJ_FLAG_HIDDEN);
        else {
            if (values[i] != nixie_values[i]) {
                lv_image_set_src(nixie_digits[i], &source.nixie->digits[values[i]]);
                nixie_values[i] = values[i];
            }
            lv_obj_remove_flag(nixie_digits[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    for (auto *dot : nixie_dots) {
        if (ready) lv_obj_remove_flag(dot, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
    }
}

struct Renderer { ClockStyleInfo info; void (*build)(); void (*render)(const tm &, bool); };
const Renderer registry[] = {
    {{ClockStyle::Minimal, "极简数字", "Minimal", "大号数字，日期与星期分栏显示", "Large time with a separate date column"}, build_minimal, render_minimal},
    {{ClockStyle::Digital, "数码管", "Digital", "绿色七段数码管，独立显示秒钟", "Mint seven-segment digits with seconds"}, build_digital, render_digital},
    {{ClockStyle::Nixie, "辉光管", "Nixie", "黑底玻璃管，时.分.秒", "Glass tubes on black, HH.MM.SS"}, build_nixie, render_nixie}
};

const Renderer &renderer() {
    for (const auto &entry : registry) if (entry.info.id == selected) return entry;
    return registry[0];
}

void update(lv_timer_t *) {
    if (lv_screen_active() != root) return;
    time_t now = std::time(nullptr);
    bool ready = source.time_ready && source.time_ready();
    if (now == last_second && ready == last_ready) return;
    last_second = now;
    last_ready = ready;
    tm local = {};
    if (ready && !localtime_r(&now, &local)) ready = false;
    renderer().render(local, ready);
    if (selected == ClockStyle::Nixie) return;
    char seconds[24], date[128];
    if (ready) {
        snprintf(seconds, sizeof(seconds), selected == ClockStyle::Digital ? "%02d SEC" : "%02d", local.tm_sec);
        static const char *cn[] = {"星期日","星期一","星期二","星期三","星期四","星期五","星期六"};
        static const char *en[] = {"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
        if (selected == ClockStyle::Minimal)
            snprintf(date, sizeof(date), "%s\n\n%02d / %02d\n\n%d", localized ? cn[local.tm_wday] : en[local.tm_wday], local.tm_mon + 1, local.tm_mday, local.tm_year + 1900);
        else snprintf(date, sizeof(date), "%d.%02d.%02d  /  %s", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, localized ? cn[local.tm_wday] : en[local.tm_wday]);
    } else {
        snprintf(seconds, sizeof(seconds), selected == ClockStyle::Digital ? "-- SEC" : "--");
        snprintf(date, sizeof(date), "%s", tr("等待联网校时", "Waiting for network time"));
    }
    lv_label_set_text(seconds_label, seconds);
    lv_label_set_text(date_label, date);
}
} // namespace

size_t clock_ui_style_count() { return sizeof(registry) / sizeof(registry[0]); }
const ClockStyleInfo &clock_ui_style_info(size_t index) { return registry[index < clock_ui_style_count() ? index : 0].info; }
lv_obj_t *clock_ui_screen() { return root; }

void clock_ui_set_style(ClockStyle style) {
    selected = clock_style_valid(style) ? style : ClockStyle::Minimal;
    lv_obj_clean(content);
    date_label = seconds_label = time_label = nullptr;
    lv_obj_set_style_bg_color(root, lv_color_hex(selected == ClockStyle::Nixie ? 0x000000 : bg), 0);
    renderer().build();
    last_second = -1;
    update(nullptr);
}

void clock_ui_create(const ClockUiConfig &config) {
    source = config;
    small_font = lyrics_ui_small_font();
    localized = small_font != nullptr;
    if (!small_font) small_font = LV_FONT_DEFAULT;
    body_font = lyrics_ui_body_font();
    if (!body_font) body_font = LV_FONT_DEFAULT;
    number_font = source.font_data ? lv_tiny_ttf_create_data(source.font_data, source.font_size, 200) : nullptr;
    seconds_font = source.font_data ? lv_tiny_ttf_create_data(source.font_data, source.font_size, 56) : nullptr;
    if (!number_font) number_font = LV_FONT_DEFAULT;
    if (!seconds_font) seconds_font = body_font;
    root = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(root, lv_color_hex(bg), 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    content = lv_obj_create(root);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, 1280, 452);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    clock_ui_set_style(config.initial);
    lv_timer_create(update, 200, nullptr);
}

void clock_ui_open() {
    lv_screen_load(root);
    last_second = -1;
    update(nullptr);
}
