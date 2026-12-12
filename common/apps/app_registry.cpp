#include "app_registry.h"
#include "settings_app.h"
#include "music_ui.h"
#include "lyrics_ui.h"
#include "pet_ui.h"

namespace {
AppServices services;
lv_obj_t *settings() { return settings_app_create(services); }
lv_obj_t *lyrics() { return services.lyrics_screen; }
bool lyrics_ready() { return services.lyrics_ready; }
void lyrics_enter() { lyrics_ui_set_active(true); }
void lyrics_leave() { lyrics_ui_set_active(false); }
lv_obj_t *music() { music_ui_create(services.music); return music_ui_screen(); }
lv_obj_t *clock() { clock_ui_create(services.clock); return clock_ui_screen(); }

const AppDefinition definitions[] = {
    {"settings", "设置", "Settings", AppIcon::Settings, "Wi-Fi / 时钟 / 文件", "Wi-Fi / Clock / Files",
        settings, settings_app_enter, settings_app_leave},
    {"lyrics", "歌词", "Lyrics", AppIcon::Lyrics, "上位机实时同步", "Live lyrics",
        lyrics, lyrics_enter, lyrics_leave, lyrics_ready},
    {"music", "音乐", "Music", AppIcon::Music, "本地播放 / 歌词 / 频谱", "Player / Lyrics / FFT",
        music, music_ui_enter, music_ui_leave},
    {"clock", "时钟", "Clock", AppIcon::Clock, "自动校时 / 多种风格", "Network time / Styles",
        clock, clock_ui_enter, clock_ui_leave},
    {"pet", "桌宠", "Companion", AppIcon::Pet, "月社妃", "Yueshefei", pet_ui_create, nullptr, nullptr},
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
