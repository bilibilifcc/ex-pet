#pragma once
#include <array>
#include <string>
#include <vector>
#include <cstdint>

struct MusicSnapshot {
    bool storage_ready = false, playing = false, usb_mode = false;
    int selected = -1;
    uint32_t revision = 0, track_revision = 0;
    uint32_t position_ms = 0, duration_ms = 0;
    bool duration_estimated = false;
    int volume = 45;
    std::string title, message;
    std::vector<std::string> songs;
    std::array<std::string, 5> lyrics;
    std::string translation;
    float word_progress = -1;
    std::array<uint8_t, 32> spectrum{};
};
enum class MusicCommand { Play, Toggle, Previous, Next, Seek, Scan, Usb, Volume, UsbExit, Stop };
struct MusicSpectrumSnapshot {
    bool playing = false;
    uint32_t track_revision = 0;
    std::array<uint8_t, 32> bands{};
    uint32_t analyses = 0, analysis_us = 0, analysis_max_us = 0;
};
struct MusicActions {
    bool (*request)(MusicCommand, int) = nullptr;
    bool (*snapshot)(MusicSnapshot &) = nullptr;
    bool (*spectrum)(MusicSpectrumSnapshot &) = nullptr;
    void (*set_spectrum_visible)(bool) = nullptr;
};
