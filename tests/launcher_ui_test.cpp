#include "snapshot.h"
#include "app_ui.h"
#include "launcher.h"
#include "lyrics_ui.h"
#include <cstring>
#include <iterator>

namespace {
wallpaper::Frame frame;
wallpaper::State settings;
uint32_t now;
lv_point_t point;
bool pressed;
lv_indev_t *input;

void touch(int x, int y, bool down) {
    point = {x, y};
    pressed = down;
    now += 16;
    lv_indev_read(input);
    lv_timer_handler();
}
void tap(int x, int y) {
    touch(x, y, true);
    touch(x, y, false);
    now += 550;
    lv_timer_handler();
}
std::vector<char> read_font(const char *path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
}

namespace wallpaper {
const State &state() { return settings; }
bool select(const std::string &key) {
    for (unsigned i = 0; i < std::size(presets); ++i) {
        if (key != presets[i].key) continue;
        frame.paint(i);
        frame.blur();
        launcher_set_wallpaper(&frame);
        settings.current = key;
        settings.status = Status::Ready;
        return true;
    }
    return false;
}
}

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Failed: %s at %d\\n", #test, __LINE__); return 1; } } while (0)
int main(int argc, char **argv) {
    const bool capture = argc > 1 && !strcmp(argv[1], "--snapshots");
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
    CHECK(lyrics_ui_create(regular.data(), regular.size(), medium.data(), medium.size()));
    CHECK(wallpaper::select("aurora"));
    app_ui_create(lv_screen_active(), true, {}, {});
    AppWifiState wifi;
    wifi.connected = true;
    app_ui_update_wifi(wifi);
    BatteryState battery;
    battery.available = battery.present = true;
    battery.percent = 87;
    app_ui_update_battery(battery);
    auto *home = lv_screen_active();
    touch(0, 0, false);
    if (capture) CHECK(snapshot("launcher.bmp"));
    tap(1102, 218);
    CHECK(lv_screen_active() != home);
    tap(130, 278);
    tap(630, 286);
    if (capture) CHECK(snapshot("launcher-settings.bmp"));
    tap(605, 266);
    CHECK(settings.current == "tide");
    app_manager_home();
    touch(0, 0, false);
    if (capture) CHECK(snapshot("launcher-tide.bmp"));
    CHECK(wallpaper::select("dusk"));
    auto *strip = lv_obj_get_child(home, -1);
    lv_obj_scroll_to_x(strip, 170, LV_ANIM_OFF);
    touch(0, 0, false);
    CHECK(lv_obj_get_scroll_x(strip) == 170);
    if (capture) CHECK(snapshot("launcher-dusk.bmp"));
    return 0;
}
