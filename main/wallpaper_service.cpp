#include "wallpaper_service.h"
#include "launcher.h"
#include "storage.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include <algorithm>
#include <cstring>
#include <dirent.h>
#include <new>
#include <strings.h>

namespace {
using namespace wallpaper;
constexpr char folder[] = "/sdcard/wallpapers";
constexpr uint32_t refresh = 1, change = 2;
TaskHandle_t worker;
State ui;
Frame *active;
std::string requested;

bool is_wallpaper(const std::string &name) {
    return name.size() > 4 && name.size() <= 200 && name[0] != '.' &&
           name.find_first_of("/\\:") == std::string::npos && !strcasecmp(name.c_str() + name.size() - 4, ".bmp");
}

std::vector<std::string> scan() {
    std::vector<std::string> names;
    if (!storage_acquire()) return names;
    DIR *dir = opendir(folder);
    if (dir) {
        while (auto *file = readdir(dir)) {
            if (file->d_type != DT_DIR && is_wallpaper(file->d_name)) names.emplace_back(file->d_name);
        }
        closedir(dir);
    }
    storage_release();
    std::sort(names.begin(), names.end());
    return names;
}

Frame *load(const std::string &key) {
    void *memory = heap_caps_malloc(sizeof(Frame), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) return nullptr;
    auto *frame = new (memory) Frame;
    for (unsigned i = 0; i < std::size(presets); ++i) {
        if (key == presets[i].key) {
            frame->paint(i);
            frame->blur();
            return frame;
        }
    }
    bool ok = false;
    if (is_wallpaper(key) && storage_acquire()) {
        auto *file = fopen((std::string(folder) + "/" + key).c_str(), "rb");
        if (file) {
            ok = frame->read_bmp(file);
            fclose(file);
        }
        storage_release();
    }
    if (!ok) {
        heap_caps_free(frame);
        return nullptr;
    }
    frame->blur();
    return frame;
}

std::string saved_choice() {
    nvs_handle_t handle;
    char name[201] = {};
    size_t size = sizeof(name);
    if (nvs_open("launcher", NVS_READONLY, &handle) == ESP_OK) {
        const auto result = nvs_get_str(handle, "wallpaper", name, &size);
        nvs_close(handle);
        if (result == ESP_OK) return name;
    }
    return presets[0].key;
}

bool save(const std::string &name) {
    nvs_handle_t handle;
    if (nvs_open("launcher", NVS_READWRITE, &handle) != ESP_OK) return false;
    bool ok = nvs_set_str(handle, "wallpaper", name.c_str()) == ESP_OK && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return ok;
}

void run(void *) {
    for (;;) {
        uint32_t jobs;
        xTaskNotifyWait(0, UINT32_MAX, &jobs, portMAX_DELAY);
        if (jobs & refresh) {
            auto files = scan();
            lvgl_port_lock(0);
            ui.files.swap(files);
            lvgl_port_unlock();
        }
        if (jobs & change) {
            lvgl_port_lock(0);
            auto key = requested;
            lvgl_port_unlock();
            Frame *next = load(key);
            const bool saved = next && save(key);
            lvgl_port_lock(0);
            if (next) {
                launcher_set_wallpaper(next);
                std::swap(active, next);
                ui.current = key;
                ui.status = saved ? Status::Ready : Status::SaveFailed;
            } else {
                ui.status = Status::ReadFailed;
            }
            lvgl_port_unlock();
            heap_caps_free(next);
        }
    }
}
} // namespace

void wallpaper_service_start() {
    ui.files = scan();
    ui.current = saved_choice();
    active = load(ui.current);
    if (!active && ui.current != presets[0].key) {
        ESP_LOGW("launcher", "壁纸不可用，使用默认壁纸");
        ui.current = presets[0].key;
        active = load(ui.current);
    }
    if (active) {
        launcher_set_wallpaper(active);
        ESP_LOGI("launcher", "首页壁纸已载入，PSRAM %u 字节", unsigned(sizeof(Frame)));
    } else {
        ESP_LOGW("launcher", "PSRAM 不足，使用纯色背景");
    }
    if (xTaskCreate(run, "wallpaper", 10240, nullptr, 2, &worker) == pdPASS) ui.status = Status::Ready;
}

void wallpaper_files_changed() {
    if (worker) xTaskNotify(worker, refresh, eSetBits);
}

namespace wallpaper {
const State &state() { return ui; }
bool select(const std::string &key) {
    if (!worker || ui.status == Status::Loading) return false;
    requested = key;
    ui.status = Status::Loading;
    xTaskNotify(worker, change, eSetBits);
    return true;
}
} // namespace wallpaper
