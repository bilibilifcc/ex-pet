#include "wallpaper.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace wallpaper {
namespace {
struct Color {
    int r, g, b;
    Color() = default;
    constexpr Color(int rgb) : r(rgb >> 16), g((rgb >> 8) & 255), b(rgb & 255) {}
    constexpr Color(int red, int green, int blue) : r(red), g(green), b(blue) {}
    uint16_t pack(int noise = 0) const {
        return (std::min(255, r + noise) >> 3) << 11 |
               (std::min(255, g + noise / 2) >> 2) << 5 | (std::min(255, b + noise) >> 3);
    }
};

Color mix(Color a, Color b, int t) {
    return {a.r + ((b.r - a.r) * t >> 8), a.g + ((b.g - a.g) * t >> 8), a.b + ((b.b - a.b) * t >> 8)};
}

// Gradients follow the contours of overlapping waves. Only the control points
// use floating point, with ordered dithering to avoid bands on the RGB565 LCD.
constexpr Color palettes[][10] = {
    {0x170D42,0x2348B8,0xE88DFF,0xFFB7A2,0x9B47D6,0x381C9A,0x81F8FF,0x148FEF,0x2731AD,0x080F3D},
    {0x031F39,0x00698B,0x7DF5E8,0xD7FFE4,0x139CAB,0x034977,0xB9F7FF,0x4386DF,0x233A85,0x071734},
    {0x361536,0xAD3F72,0xFF8F85,0xFFE7AD,0xEF5165,0x861150,0xF38CCB,0x9253D6,0x452379,0x1F0C43}
};
constexpr unsigned char dither[4][4] = {{0,4,1,5},{6,2,7,3},{1,5,0,4},{7,3,6,2}};

int shade(int y) {
    // Leave contrast for the status indicators and labels, even on white photos.
    const int top = std::max(0, 115 - y);
    const int distance = y - 294;
    const int labels = std::max(0, 10000 - distance * distance) / 100;
    return 256 - top * top / 138 - labels * labels / 92;
}

uint32_t le32(const uint8_t *p) {
    return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
} // namespace

void Frame::paint(unsigned preset) {
    const Color *p = palettes[preset];
    struct Stop { int y; Color color; };
    for (int x = 0; x < width; ++x) {
        const float u = float(x) / width;
        const float phase = u * 6.2831853f + preset * 1.6f;
        const int crest = 135 + int(103 * std::sin(phase + 0.36f) - 50 * std::sin(phase * 1.65f));
        const float horizon = 264 + 102 * std::sin(phase - 1.36f);
        const int front = int(horizon);
        const int coverage = int((horizon - front) * 256);
        const int glow = int(127 + 127 * std::cos(phase + 0.45f));
        const Stop back[] = {
            {-240, p[0]}, {crest - 170, mix(p[0], p[1], glow)},
            {crest - 35, mix(p[1], p[2], glow)}, {crest - 1, mix(p[2], p[3], glow)},
            {crest + 2, mix(p[4], p[2], glow / 2)}, {crest + 70, mix(p[5], p[4], glow / 2)},
            {crest + 500, p[0]}
        };
        const Stop wave[] = {
            {front, mix(p[6], p[4], glow / 2)}, {front + 5, mix(p[7], p[6], 110)},
            {front + 60, mix(p[7], p[8], glow)}, {front + 160, p[8]}, {front + 320, p[9]}
        };
        auto *stop = back;
        for (int y = 0; y < height; ++y) {
            if (y == front + 1) stop = wave;
            while (y >= stop[1].y) ++stop;
            int t = (y - stop->y) * 256 / (stop[1].y - stop->y);
            auto color = mix(stop->color, stop[1].color, t);
            if (y == front) color = mix(wave[0].color, color, coverage);
            pixels[y][x] = mix(0, color, shade(y)).pack(dither[y % 4][x % 4]);
        }
    }
}

bool Frame::read_bmp(FILE *file) {
    // Qt writes bottom-up, uncompressed BGR24. At this width rows have no padding.
    uint8_t header[54], row[width * 3];
    if (!file || fread(header, 1, sizeof(header), file) != sizeof(header) ||
        std::memcmp(header, "BM", 2) || le32(header + 2) != bmp_size || le32(header + 10) != 54 ||
        le32(header + 14) != 40 || le32(header + 18) != width || le32(header + 22) != height ||
        le32(header + 26) != (24 << 16 | 1) || le32(header + 30)) return false;
    for (int y = height - 1; y >= 0; --y) {
        if (fread(row, 1, sizeof(row), file) != sizeof(row)) return false;
        const int light = shade(y) * 4 / 5;
        for (int x = 0; x < width; ++x) {
            const auto *bgr = row + x * 3;
            pixels[y][x] = mix(0, {bgr[2], bgr[1], bgr[0]}, light).pack(dither[y % 4][x % 4]);
        }
    }
    return fgetc(file) == EOF && !ferror(file);
}

void Frame::blur() {
    // Sample a 48 px box on an 8 px grid, then interpolate between scan lines.
    constexpr int step = 8, columns = width / step + 1;
    Color lines[2][columns];
    for (int y = 0; y <= tile_size; y += step) {
        auto *next = lines[(y / step) % 2];
        for (int x = 0; x <= width; x += step) {
            int r = 0, g = 0, b = 0;
            // Stagger the samples to avoid picking only one phase of the dither.
            for (int dy = -24; dy < 24; dy += 4) {
                for (int dx = -24; dx < 24; dx += 4) {
                    int sy = tile_top + y + dy + ((dx + 24) / 4 % 4);
                    int sx = x + dx + ((dy + 24) / 4 % 4);
                    auto c = pixels[sy][std::clamp(sx, 0, width - 1)];
                    r += (c >> 11) << 3;
                    g += ((c >> 5) & 63) << 2;
                    b += (c & 31) << 3;
                }
            }
            next[x / step] = {r / 144, g / 144, b / 144};
        }
        if (!y) continue;
        auto *prev = lines[1 - (y / step) % 2];
        for (int j = 0; j < step; ++j) {
            const int row = y - step + j;
            Color left = mix(prev[0], next[0], j * 32);
            for (int n = 1; n < columns; ++n) {
                Color right = mix(prev[n], next[n], j * 32);
                for (int i = 0; i < step; ++i) {
                    const int x = (n - 1) * step + i;
                    Color base = mix(mix(left, right, i * 32), 0x10182E, 84);
                    const int sheen = 72 - row * 52 / tile_size + std::max(0, 8 - row) * 4;
                    glass[row][x] = mix(base, 0xF5FCFF, sheen).pack(dither[row % 4][x % 4]);
                }
                left = right;
            }
        }
    }
}
} // namespace wallpaper
