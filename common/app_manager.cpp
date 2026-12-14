#include "app_manager.h"
#include <cstring>

namespace {
constexpr int edge_width = 24;
constexpr size_t max_apps = 16, max_pages = 32;
struct Application { const AppDefinition *definition; lv_obj_t *root; } apps[max_apps];
struct Page {
    lv_obj_t *screen;
    Application *app;
    void (*back)();
    lv_point_t start;
    bool tracking;
} pages[max_pages];
size_t app_count, page_count;
lv_obj_t *home_screen;
bool display_active = true;

Application *find(const char *id) {
    if (id) for (size_t i = 0; i < app_count; ++i)
        if (std::strcmp(id, apps[i].definition->id) == 0) return &apps[i];
    return nullptr;
}

void page_event(lv_event_t *event) {
    if (!display_active) return;
    const auto *app = static_cast<Application *>(lv_event_get_user_data(event));
    auto callback = lv_event_get_code(event) == LV_EVENT_SCREEN_LOADED ?
        app->definition->enter : app->definition->leave;
    if (callback) callback();
}

void edge_swipe(lv_event_t *event) {
    auto *page = static_cast<Page *>(lv_event_get_user_data(event));
    auto code = lv_event_get_code(event);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) return;
    auto *input = lv_event_get_indev(event);
    if (!input || !display_active || lv_screen_active() != page->screen) { page->tracking = false; return; }
    if (code == LV_EVENT_PRESSED) {
        lv_indev_get_point(input, &page->start);
        page->tracking = true;
        return;
    }
    if (code == LV_EVENT_PRESS_LOST) { page->tracking = false; return; }
    if (code != LV_EVENT_RELEASED || !page->tracking) return;
    page->tracking = false;
    lv_point_t point;
    lv_indev_get_point(input, &point);
    const int dx = point.x - page->start.x;
    const int inward = page->start.x < edge_width ? dx : -dx;
    const int width = lv_display_get_horizontal_resolution(lv_indev_get_display(input));
    // 仅松手时看最终净位移，阈值为逻辑屏幕宽度的1/10（向上取整）。
    // 已经抬手，不再设置wait_release，避免吞掉下一次正常触摸。
    if (width > 0 && inward > 0 && inward >= (width + 9) / 10) {
        if (page->back) page->back();
        else app_manager_home();
        return;
    }
}
} // namespace

bool app_manager_init(lv_obj_t *home, const AppDefinition *definitions, size_t count) {
    if (home_screen || !home || !definitions || count > max_apps) return false;
    for (size_t i = 0; i < count; ++i) {
        if (!definitions[i].id || !definitions[i].create) return false;
        for (size_t j = 0; j < i; ++j)
            if (std::strcmp(definitions[i].id, definitions[j].id) == 0) return false;
    }
    home_screen = home;
    app_count = count;
    for (size_t i = 0; i < count; ++i) apps[i] = {&definitions[i], nullptr};
    return true;
}

bool app_manager_bind_page(const char *id, lv_obj_t *screen, bool edge_back, void (*back)()) {
    auto *app = find(id);
    if (!app || !screen) return false;
    for (size_t i = 0; i < page_count; ++i)
        if (pages[i].screen == screen) return pages[i].app == app;
    if (page_count == max_pages) return false;
    auto *page = &pages[page_count++];
    *page = {screen, app, back, {}, false};
    lv_obj_add_event_cb(screen, page_event, LV_EVENT_SCREEN_LOADED, app);
    // LVGL 在旧页 UNLOADED 前发送新页 LOADED；提前 leave，保证同应用换页时顺序正确。
    lv_obj_add_event_cb(screen, page_event, LV_EVENT_SCREEN_UNLOAD_START, app);
    if (edge_back) {
        // 两侧独立的 24px 热区共用同一返回回调。离开热区仍由 PRESS_LOCK 跟踪。
        const lv_align_t sides[] = {LV_ALIGN_LEFT_MID, LV_ALIGN_RIGHT_MID};
        for (auto side : sides) {
            auto *edge = lv_obj_create(screen);
            lv_obj_remove_style_all(edge);
            lv_obj_set_size(edge, edge_width, lv_pct(100));
            lv_obj_align(edge, side, 0, 0);
            lv_obj_add_flag(edge, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK | LV_OBJ_FLAG_IGNORE_LAYOUT));
            lv_obj_remove_flag(edge, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_CHAIN_HOR |
                                     LV_OBJ_FLAG_SCROLL_CHAIN_VER | LV_OBJ_FLAG_EVENT_BUBBLE |
                                     LV_OBJ_FLAG_GESTURE_BUBBLE));
            lv_obj_add_event_cb(edge, edge_swipe, LV_EVENT_ALL, page);
        }
    }
    return true;
}

bool app_manager_open(const char *id) {
    auto *app = find(id);
    if (!app || (app->definition->available && !app->definition->available())) return false;
    if (!app->root) {
        auto *root = app->definition->create();
        if (!root || !app_manager_bind_page(id, root)) return false;
        app->root = root;
    }
    if (lv_screen_active() != app->root) lv_screen_load(app->root);
    return true;
}

void app_manager_home() {
    if (home_screen && lv_screen_active() != home_screen) lv_screen_load(home_screen);
}

void app_manager_set_display_active(bool active) {
    if (active == display_active) return;
    display_active = active;
    for (size_t i = 0; i < page_count; ++i) {
        if (pages[i].screen != lv_screen_active()) continue;
        auto callback = active ? pages[i].app->definition->enter : pages[i].app->definition->leave;
        if (callback) callback();
        break;
    }
}
