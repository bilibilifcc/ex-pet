#include "app_theme.h"
#include "clock_ui.h"
#include "lyrics_ui.h"
#include <cstdio>
#include <ctime>
#include <sys/time.h>
#include <algorithm>

namespace {
lv_timer_t *refresh_timer;
constexpr auto bg = app_theme::background, fg = app_theme::foreground, accent = app_theme::accent, muted = app_theme::muted;
lv_obj_t *root, *content, *date_label, *seconds_label, *time_label;
lv_obj_t *segments[4][7];
lv_obj_t *nixie_tubes[8], *nixie_notice;
int nixie_values[8];
constexpr int dot_value = 10;
enum class WorldlinePhase { Clock, Scrambling, Holding };
WorldlinePhase worldline_phase = WorldlinePhase::Clock;
uint32_t worldline_started, worldline_hold_started, last_random_frame;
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
    // 八个等宽管位：钟表为 HH.MM.SS，世界线为 0.xxxxxx。
    for (int i = 0; i < 8; ++i) {
        nixie_tubes[i] = lv_image_create(content);
        lv_obj_remove_flag(nixie_tubes[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(nixie_tubes[i], 46 + 150 * i, 25);
        lv_image_set_src(nixie_tubes[i], &source.nixie->digits[0]);
        lv_obj_add_flag(nixie_tubes[i], LV_OBJ_FLAG_HIDDEN);
        nixie_values[i] = -1;
    }
    nixie_notice = label(tr("等待联网校时", "Waiting for network time"), 240, 208, 800, body_font, muted);
    lv_obj_set_style_text_align(nixie_notice, LV_TEXT_ALIGN_CENTER, 0);
}

void set_nixie_tube(int index, int value) {
    if (nixie_values[index] != value) {
        const auto *image = value == dot_value ? &source.nixie->dot : &source.nixie->digits[value];
        lv_image_set_src(nixie_tubes[index], image);
        nixie_values[index] = value;
    }
    lv_obj_remove_flag(nixie_tubes[index], LV_OBJ_FLAG_HIDDEN);
}

uint32_t random_below(uint32_t limit) {
    return source.random_value ? source.random_value() % limit : lv_rand(0, limit - 1);
}

bool render_worldline() {
    if (worldline_phase == WorldlinePhase::Clock) return false;
    if (worldline_phase == WorldlinePhase::Holding) {
        if (lv_tick_elaps(worldline_hold_started) < 3000) return true;
        worldline_phase = WorldlinePhase::Clock;
        last_second = -1; // 立即重新读取当前系统时间，不恢复动画开始时的旧时间。
        return false;
    }
    const uint32_t elapsed = lv_tick_elaps(worldline_started);
    lv_obj_add_flag(nixie_notice, LV_OBJ_FLAG_HIDDEN);
    if (worldline_phase == WorldlinePhase::Scrambling && elapsed >= 1000) {
        // 严格位于0与1之间，保留六位小数；小数点占第二个完整玻璃管。
        uint32_t fraction = 1 + random_below(999999);
        set_nixie_tube(0, 0);
        set_nixie_tube(1, dot_value);
        for (int i = 7; i >= 2; --i) {
            set_nixie_tube(i, fraction % 10);
            fraction /= 10;
        }
        worldline_phase = WorldlinePhase::Holding;
        worldline_hold_started = lv_tick_get();
        lv_timer_set_period(refresh_timer, 3000);
        lv_timer_reset(refresh_timer);
    } else if (worldline_phase == WorldlinePhase::Scrambling && lv_tick_elaps(last_random_frame) >= 40) {
        last_random_frame = lv_tick_get();
        // 包括原小数点在内的全部八管都暂时显示0～9。
        for (int i = 0; i < 8; ++i) set_nixie_tube(i, random_below(10));
    }
    return true;
}

void click_worldline(lv_event_t *) {
    if (selected != ClockStyle::Nixie || !source.nixie || worldline_phase != WorldlinePhase::Clock) return;
    worldline_phase = WorldlinePhase::Scrambling;
    lv_timer_set_period(refresh_timer, 40);
    lv_timer_reset(refresh_timer);
    worldline_started = lv_tick_get();
    last_random_frame = worldline_started - 40;
    render_worldline();
}

void clock_unloaded(lv_event_t *) {
    worldline_phase = WorldlinePhase::Clock;
    last_second = -1;
}

void render_nixie(const tm &local, bool ready) {
    if (!source.nixie) return;
    if (ready) lv_obj_add_flag(nixie_notice, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(nixie_notice, LV_OBJ_FLAG_HIDDEN);
    int values[] = {local.tm_hour / 10, local.tm_hour % 10, dot_value, local.tm_min / 10, local.tm_min % 10, dot_value, local.tm_sec / 10, local.tm_sec % 10};
    for (int i = 0; i < 8; ++i) {
        if (!ready) lv_obj_add_flag(nixie_tubes[i], LV_OBJ_FLAG_HIDDEN);
        else set_nixie_tube(i, values[i]);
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
    if (selected == ClockStyle::Nixie && render_worldline()) return;
    timeval wall{};
    gettimeofday(&wall, nullptr);
    if (refresh_timer) lv_timer_set_period(refresh_timer, std::max(20U, 1000U - unsigned(wall.tv_usec / 1000)));
    time_t now = wall.tv_sec;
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
    worldline_phase = WorldlinePhase::Clock;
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
    lv_obj_add_event_cb(root, click_worldline, LV_EVENT_SHORT_CLICKED, nullptr);
    lv_obj_add_event_cb(root, clock_unloaded, LV_EVENT_SCREEN_UNLOADED, nullptr);
    content = lv_obj_create(root);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, 1280, 452);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    clock_ui_set_style(config.initial);
    refresh_timer = lv_timer_create(update, 1000, nullptr);
    lv_timer_pause(refresh_timer);
}

void clock_ui_enter() {
    worldline_phase = WorldlinePhase::Clock;
    lv_timer_resume(refresh_timer);
    lv_timer_reset(refresh_timer);
    last_second = -1;
    update(nullptr);
}

void clock_ui_leave() { if (refresh_timer) lv_timer_pause(refresh_timer); }
