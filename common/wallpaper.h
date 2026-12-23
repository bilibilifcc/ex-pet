#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace wallpaper {
constexpr int width = 1280, height = 452;
constexpr int tile_size = 128, tile_top = 133;
constexpr size_t bmp_size = 54 + width * height * 3;
struct Preset { const char *key, *cn, *en; };
inline constexpr Preset presets[] = {
    {"aurora", "极光", "Aurora"}, {"tide", "潮汐", "Tide"}, {"dusk", "暮霞", "Dusk"}
};

// Only the horizontal strip behind the icons needs a second, defocused image.
struct Frame {
    uint16_t pixels[height][width];
    uint16_t glass[tile_size][width];
    void paint(unsigned preset);
    bool read_bmp(FILE *file);
    void blur();
};

// The service publishes completed frames and the catalogue under the LVGL lock.
enum class Status { Ready, Loading, ReadFailed, SaveFailed, Unavailable };
struct State {
    std::vector<std::string> files;
    std::string current = presets[0].key;
    Status status = Status::Unavailable;
};
const State &state();
bool select(const std::string &key);
} // namespace wallpaper
