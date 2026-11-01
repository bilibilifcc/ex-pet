#include "app_manager.h"
#include <cstring>

namespace {
constexpr size_t max_apps = 16, max_pages = 32;
struct Application { const AppDefinition *definition; lv_obj_t *root; } apps[max_apps];
struct Page { lv_obj_t *screen; Application *app; bool long_press_home; } pages[max_pages];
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

void long_press(lv_event_t *event) {
    const auto *active = lv_screen_active();
    for (size_t i = 0; i < page_count; ++i) {
        if (pages[i].screen != active || !pages[i].long_press_home) continue;
        auto *input = static_cast<lv_indev_t *>(lv_event_get_user_data(event));
        if (lv_indev_get_press_moved(input)) return;
        lv_indev_wait_release(input);
        app_manager_home();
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
    for (auto *input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input)) {
        if (lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER) continue;
        lv_indev_set_long_press_time(input, 800);
        lv_indev_add_event_cb(input, long_press, LV_EVENT_LONG_PRESSED, input);
    }
    return true;
}

bool app_manager_bind_page(const char *id, lv_obj_t *screen, bool long_press_home) {
    auto *app = find(id);
    if (!app || !screen) return false;
    for (size_t i = 0; i < page_count; ++i)
        if (pages[i].screen == screen) return pages[i].app == app;
    if (page_count == max_pages) return false;
    pages[page_count++] = {screen, app, long_press_home};
    lv_obj_add_event_cb(screen, page_event, LV_EVENT_SCREEN_LOADED, app);
    // LVGL 在旧页 UNLOADED 前发送新页 LOADED；提前 leave，保证同应用换页时顺序正确。
    lv_obj_add_event_cb(screen, page_event, LV_EVENT_SCREEN_UNLOAD_START, app);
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
