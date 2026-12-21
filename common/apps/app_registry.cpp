#include "app_registry.h"
#include "settings_app.h"
#include "timing_app.h"
#include "lyrics_ui.h"
#include "pet_ui.h"

namespace {
AppServices services;
lv_obj_t *settings() { return settings_app_create(services); }
lv_obj_t *lyrics() { return services.lyrics_screen; }
bool lyrics_ready() { return services.lyrics_ready; }
void lyrics_enter() { lyrics_ui_set_active(true); }
void lyrics_leave() { lyrics_ui_set_active(false); }
lv_obj_t *clock() { clock_ui_create(services.clock); return clock_ui_screen(); }

const AppDefinition definitions[] = {
    {"pet", "桌宠", "Companion", AppIcon::Pet, "月社妃", "Yueshefei", pet_ui_create, nullptr, nullptr},
    {"lyrics", "歌词", "Lyrics", AppIcon::Lyrics, "上位机实时同步", "Live lyrics",
        lyrics, lyrics_enter, lyrics_leave, lyrics_ready},
    {"clock", "时钟", "Clock", AppIcon::Clock, "自动校时 / 多种风格", "Network time / Styles",
        clock, clock_ui_enter, clock_ui_leave},
    {"settings", "设置", "Settings", AppIcon::Settings, "Wi-Fi / 时钟 / 文件", "Wi-Fi / Clock / Files",
        settings, settings_app_enter, settings_app_leave},
    {"timing", "TIMING", "TIMING", AppIcon::Timing, "番茄钟 / 定时器 / 秒表", "Focus / Timer / Stopwatch",
        timing_app_create, timing_app_enter, timing_app_leave},
};
} // namespace

void app_registry_configure(const AppServices &config) { services = config; }
const AppDefinition *app_registry(size_t &count) {
    count = sizeof(definitions) / sizeof(definitions[0]);
    return definitions;
}
void app_registry_set_clock_style(ClockStyle style) {
    services.clock.initial = style;
    if (clock_ui_screen()) clock_ui_set_style(style);
}
