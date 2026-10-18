#include "album_palette.h"
#include <cstdlib>
#include <cstdio>
static void check(bool value) { if (!value) std::exit(1); }
int main() {
    for (uint32_t color : {0xe03040u, 0x2060d0u, 0x20a050u}) {
        std::vector<uint8_t> data(400 * 4);
        for (size_t i = 0; i < data.size(); i += 4) {
            data[i] = color & 255; data[i + 1] = (color >> 8) & 255; data[i + 2] = (color >> 16) & 255; data[i + 3] = 255;
        }
        auto palette = album_palette(data);
        check(palette.dominant == color);
        int r = (palette.accent >> 16) & 255, g = (palette.accent >> 8) & 255, b = palette.accent & 255;
        check(r * .2126 + g * .7152 + b * .0722 >= 175);
        if (color == 0xe03040) check(r > g && r > b);
        if (color == 0x2060d0) check(b > r && b > g);
    }
    check(album_palette({}).accent == 0xacf1ca);
    check(album_palette(std::vector<uint8_t>(400, 255)).accent == 0xffffff);
    std::vector<uint8_t> gray(400, 80);
    for (size_t i = 3; i < gray.size(); i += 4) gray[i] = 255;
    auto neutral = album_palette(gray);
    check(neutral.dominant == 0x505050);
    check(((neutral.accent >> 16) & 255) == (neutral.accent & 255));
    std::puts("专辑主色、亮度保护、色相保持和无封面回退检查通过");
}
