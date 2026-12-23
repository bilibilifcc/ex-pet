#include "launcher.h"
#include <cstdio>

namespace {
lv_point_t point{};
bool pressed;
uint32_t now;
int opened = -1;
int backs;
lv_obj_t *page;
lv_indev_t *input;
void poll(lv_indev_t *, lv_indev_data_t *data) {
    data->point = point;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
void step(int x, bool down) {
    point = {x, 220};
    pressed = down;
    now += 16;
    lv_indev_read(input);
    lv_timer_handler();
}
void swipe(int from, int to) {
    for (int i = 0; i <= 15; ++i) step(from + (to - from) * i / 15, true);
    step(to, false);
    for (int i = 0; i < 55; ++i) step(to, false);
}
template<int N> lv_obj_t *create() {
    opened = N;
    return lv_obj_create(nullptr);
}
} // namespace

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Failed: %s at %d\n", #test, __LINE__); return 1; } } while (0)
int main() {
    lv_init();
    lv_tick_set_cb([] { return now; });
    auto *display = lv_display_create(1280, 452);
    static unsigned char buffer[1280 * 40 * 4];
    lv_display_set_buffers(display, buffer, nullptr, sizeof(buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, [](lv_display_t *d, const lv_area_t *, uint8_t *) { lv_display_flush_ready(d); });
    input = lv_indev_create();
    lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(input, poll);
    auto *home = lv_screen_active();
    lv_obj_remove_flag(home, LV_OBJ_FLAG_SCROLLABLE);
    const AppDefinition apps[] = {
        {"a", "", "A", AppIcon::Pet, "", "Pet", create<0>},
        {"b", "", "B", AppIcon::Lyrics, "", "Lyrics", create<1>},
        {"c", "", "C", AppIcon::Clock, "", "Clock", create<2>},
        {"d", "", "D", AppIcon::Settings, "", "Settings", create<3>},
        {"e", "", "E", AppIcon::Clock, "", "Fifth", create<4>},
    };
    CHECK(app_manager_init(home, apps, 5));
    create_launcher(home, apps, 4, false, LV_FONT_DEFAULT);
    lv_obj_update_layout(home);
    auto *launcher = lv_obj_get_child(home, 0);
    auto *item = lv_obj_get_child(launcher, 0);
    auto *tile = lv_obj_get_child(item, 0);
    auto *name = lv_obj_get_child(item, 1);
    CHECK(lv_obj_get_child_count(item) == 2 && lv_obj_get_width(tile) == wallpaper::tile_size && lv_obj_get_height(tile) == wallpaper::tile_size);
    CHECK(lv_obj_get_y(name) > lv_obj_get_y(tile) + lv_obj_get_height(tile));
    CHECK(lv_obj_get_child_count(home) == 1 && lv_obj_get_child_count(launcher) == 4);
    CHECK(lv_obj_get_scroll_right(launcher) == 0);
    swipe(260, 150);
    CHECK(lv_screen_active() == home && lv_obj_get_scroll_x(launcher) == 0);
    lv_obj_t *first = nullptr;
    for (int i = 0; i < 4; ++i) {
        int x = 178 + 308 * i;
        swipe(x, x);
        CHECK(opened == i && lv_screen_active() != home);
        if (i == 0) first = lv_screen_active();
        swipe(5, 180);
        CHECK(lv_screen_active() == home);
    }
    lv_obj_delete(launcher);
    opened = -1;
    create_launcher(home, apps, 5, false, LV_FONT_DEFAULT);
    lv_obj_update_layout(home);
    launcher = lv_obj_get_child(home, 0);
    CHECK(lv_obj_get_child_count(home) == 1 && lv_obj_get_child_count(launcher) == 5);
    CHECK(lv_obj_get_scroll_right(launcher) == 308);
    swipe(900, 818);
    CHECK(opened == -1 && lv_obj_get_scroll_x(launcher) > 0 && lv_obj_get_scroll_x(launcher) < 308);
    swipe(1100, 160);
    CHECK(opened == -1 && lv_obj_get_scroll_x(launcher) == 308);
    swipe(1100, 160);
    CHECK(lv_obj_get_scroll_x(launcher) == 308 && lv_screen_active() == home);
    swipe(1102, 1102);
    CHECK(opened == 4 && lv_screen_active() != home);
    swipe(5, 109);
    CHECK(lv_screen_active() != home);
    swipe(5, 180);
    CHECK(lv_screen_active() == home && lv_obj_get_scroll_x(launcher) == 308);
    swipe(180, 1050);
    CHECK(lv_obj_get_scroll_x(launcher) == 0);
    swipe(178, 178);
    CHECK(lv_screen_active() == first);
    swipe(800, 400);
    CHECK(lv_screen_active() != home);
    swipe(1274, 1090);
    CHECK(lv_screen_active() == home);
    page = lv_obj_create(nullptr);
    CHECK(app_manager_bind_page("a", page, true, [] { ++backs; }));
    lv_screen_load(page);
    lv_obj_update_layout(page);
    swipe(12, 140);
    CHECK(backs == 1);
    swipe(1267, 1139);
    CHECK(backs == 2);
    return 0;
}
