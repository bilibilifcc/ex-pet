#pragma once
#include <windows.h>
#include <lvgl.h>
#include <filesystem>
#include <fstream>

static bool snapshot(const std::filesystem::path &path) {
    auto *buffer = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_ARGB8888);
    if (!buffer) return false;
    BITMAPFILEHEADER file = {};
    BITMAPINFOHEADER info = {};
    info.biSize = sizeof(info); info.biWidth = buffer->header.w; info.biHeight = -(LONG)buffer->header.h;
    info.biPlanes = 1; info.biBitCount = 32; info.biSizeImage = info.biWidth * buffer->header.h * 4;
    file.bfType = 0x4d42; file.bfOffBits = sizeof(file) + sizeof(info); file.bfSize = file.bfOffBits + info.biSizeImage;
    std::ofstream out(path, std::ios::binary);
    out.write((char *)&file, sizeof(file)); out.write((char *)&info, sizeof(info));
    for (uint32_t y = 0; y < buffer->header.h; ++y) out.write((char *)buffer->data + y * buffer->header.stride, buffer->header.w * 4);
    lv_draw_buf_destroy(buffer);
    return out.good();
}
