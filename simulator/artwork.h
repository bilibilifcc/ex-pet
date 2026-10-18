#pragma once
#include <lvgl.h>
#include <memory>
#include <vector>
#include <cstdint>
#include "album_palette.h"

struct Artwork {
    std::vector<uint8_t> cover_pixels, background_pixels;
    lv_image_dsc_t cover{}, background{};
    AlbumPalette palette;
};
std::shared_ptr<Artwork> decode_artwork(const std::vector<uint8_t> &encoded);
