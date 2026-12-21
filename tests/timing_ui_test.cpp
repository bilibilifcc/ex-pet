#include "snapshot.h"
#include "app_manager.h"
#include "apps/timing_app.h"
#include "lyrics_ui.h"
#include "clock_ui.h"
#include <chrono>
#include <cstdio>
#include <thread>
#include <cstring>
#include <iterator>
#include <vector>

namespace {
uint32_t now = UINT32_MAX - 2000;
lv_point_t point;
lv_indev_t *input;
bool pressed, awake, capture;
timing::Stats saved;
int alarms[3];

void step(uint32_t ms) {
    now += ms;
    lv_timer_handler();
}
void touch(int x, int y, bool down) {
    point = {x, y};
    pressed = down;
    now += 12;
    lv_indev_read(input);
    lv_timer_handler();
}
void drag(int from_x, int from_y, int to_x, int to_y) {
    for (int i = 0; i <= 8; ++i)
        touch(from_x + (to_x - from_x) * i / 8, from_y + (to_y - from_y) * i / 8, true);
    touch(to_x, to_y, false);
    step(110);
}
void tap(int x, int y) {
    touch(x, y, true);
    touch(x, y, false);
    step(110);
}
void next() { drag(643, 434, 645, 78); }
bool has(const char *label, lv_obj_t *obj = nullptr) {
    if (!obj) obj = lv_screen_active();
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return false;
    if (lv_obj_check_type(obj, &lv_label_class)) return !strcmp(label, lv_label_get_text(obj));
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if (has(label, lv_obj_get_child(obj, i))) return true;
    return false;
}
std::vector<char> read_font(const char *path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void snap(const char *name) {
    if (capture) snapshot(std::string("timing-") + name + ".bmp");
}
} // namespace

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Failed: %s at %d\n", #test, __LINE__); return 1; } } while (0)
int main(int argc, char **argv) {
    capture = argc > 1 && !strcmp(argv[1], "--snapshots");
    lv_init();
    lv_tick_set_cb([] { return now; });
    auto *display = lv_display_create(1280, 452);
    static uint8_t buffer[1280 * 40 * 4];
    lv_display_set_buffers(display, buffer, nullptr, sizeof(buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, [](lv_display_t *d, const lv_area_t *, uint8_t *) { lv_display_flush_ready(d); });
    input = lv_indev_create();
    lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(input, [](lv_indev_t *, lv_indev_data_t *data) {
        data->point = point;
        data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    });
    const auto regular = read_font("fonts/lyrics_regular.ttf"), medium = read_font("fonts/lyrics_medium.ttf");
    CHECK(!regular.empty() && !medium.empty());
    CHECK(lyrics_ui_create(regular.data(), regular.size(), medium.data(), medium.size()));
    lyrics_ui_set_active(false);
    auto *home = lv_screen_active();
    const AppDefinition apps[] = {
        {"timing", "", "", AppIcon::Timing, "", "", timing_app_create, timing_app_enter, timing_app_leave}
    };
    timing_app_configure({{}, [](const timing::Stats &stats) { saved = stats; },
        [](timing::Bell bell) { ++alarms[int(bell)]; }, [] { return true; }, [](bool active) { awake = active; }});
    CHECK(app_manager_init(home, apps, 1) && app_manager_open("timing"));
    step(140);
    snap("focus");
    CHECK(has("30 min") && has("25 min") && has("5 min"));
    tap(640, 149);
    tap(640, 149);
    snap("period");
    CHECK(has("周期时长"));
    drag(532, 250, 1160, 250);
    CHECK(has("60 min"));
    drag(1160, 250, 120, 250);
    CHECK(has("10 min"));
    drag(120, 250, 536, 250);
    CHECK(has("30 min"));
    tap(640, 370);
    CHECK(has("25 min"));
    drag(640, 375, 642, 130);
    CHECK(has("定时器") && !awake);
    drag(750, 345, 750, 436);
    CHECK(has("番茄钟") && !awake);
    drag(985, 250, 813, 250);
    CHECK(has("20 min") && has("10 min"));
    tap(640, 370);
    CHECK(has("WORKING") && !has("BREAKING") && awake);
    snap("working");
    step(20 * timing::minute);
    CHECK(has("BREAKING") && alarms[0] == 1 && saved.work_ms == 20 * timing::minute);
    snap("breaking");
    next();
    CHECK(has("定时器"));
    snap("timer");
    drag(190, 250, 120, 250);
    CHECK(has("01 : 00"));
    tap(751, 370);
    CHECK(has("暂停"));
    snap("countdown");
    tap(751, 370);
    CHECK(has("继续") && awake);
    step(70000);
    CHECK(!alarms[2]);
    tap(751, 370);
    step(60000);
    CHECK(has("时间到") && alarms[2] == 1 && awake);
    tap(495, 370);
    CHECK(has("01 : 00"));
    next();
    CHECK(has("秒表"));
    tap(752, 365);
    step(43000);
    tap(471, 366);
    CHECK(has("LAP  1"));
    snap("watch");
    next();
    step(8 * timing::minute);
    CHECK(has("番茄钟统计") && alarms[1] == 1 && saved.cycles == 1);
    snap("stats");
    next();
    CHECK(has("番茄钟统计"));
    drag(634, 95, 632, 328);
    CHECK(has("秒表"));
    drag(4, 211, 202, 212);
    CHECK(has("退出将停止所有计时"));
    snap("confirm");
    tap(465, 286);
    CHECK(!has("退出将停止所有计时") && awake);
    drag(1272, 200, 1030, 210);
    tap(764, 286);
    CHECK(lv_screen_active() == home && !awake && saved.work_ms > 20 * timing::minute);
    CHECK(app_manager_open("timing"));
    step(150);
    next();
    tap(756, 366);
    CHECK(awake);
    tap(756, 366);
    CHECK(!awake);
    tap(756, 366);
    step(timing::minute);
    CHECK(!awake && alarms[2] == 2);
    next();
    tap(752, 365);
    CHECK(awake);
    tap(752, 365);
    CHECK(!awake);
    tap(464, 365);
    drag(5, 211, 196, 222);
    CHECK(lv_screen_active() == home);
    ClockUiConfig cfg;
    cfg.initial = ClockStyle::Digital;
    cfg.time_ready = [] { return true; };
    cfg.font_data = regular.data();
    cfg.font_size = regular.size();
    clock_ui_create(cfg);
    lv_screen_load(clock_ui_screen());
    clock_ui_enter();
    lv_obj_update_layout(clock_ui_screen());
    auto *face = lv_obj_get_child(clock_ui_screen(), 0);
    CHECK(lv_obj_get_child_count_by_type(face, &lv_label_class) == 1); // date only
    lv_obj_t *dots[2]{};
    unsigned count = 0;
    for (uint32_t i = 0; i < lv_obj_get_child_count(face); ++i) {
        auto *part = lv_obj_get_child(face, i);
        if (lv_obj_get_width(part) == lv_obj_get_height(part) && count < 2)
            dots[count++] = part;
    }
    CHECK(count == 2);
    // Firmware samples wall time, so advance LVGL in real time for this check.
    using namespace std::chrono;
    const auto start = steady_clock::now();
    const auto tick = now;
    bool seen_on = false, seen_off = false;
    while (steady_clock::now() - start < seconds(2) && !(seen_on && seen_off)) {
        std::this_thread::sleep_for(milliseconds(15));
        now = tick + uint32_t(duration_cast<milliseconds>(steady_clock::now() - start).count());
        lv_timer_handler();
        timespec wall{};
        timespec_get(&wall, TIME_UTC);
        const auto ms = wall.tv_nsec / 1000000;
        if (ms % 500 < 100 || ms % 500 > 400) continue;
        for (auto *dot : dots) CHECK(lv_obj_has_flag(dot, LV_OBJ_FLAG_HIDDEN) == (ms >= 500));
        if (ms < 500 && !seen_on) { seen_on = true; snap("clock"); }
        if (ms >= 500 && !seen_off) { seen_off = true; snap("clock-off"); }
    }
    CHECK(seen_on && seen_off);
    clock_ui_set_style(ClockStyle::Minimal);
    CHECK(lv_obj_get_child_count_by_type(face, &lv_label_class) == 3);
    snap("minimal");
    clock_ui_leave();
    return 0;
}
