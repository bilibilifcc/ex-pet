#include <windows.h>
#include "artwork.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <cmath>
static void check(bool value) { if (!value) std::exit(1); }
static std::vector<uint8_t> bitmap(int width, int height) {
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info); info.biWidth = width; info.biHeight = height;
    info.biPlanes = 1; info.biBitCount = 32; info.biSizeImage = width * height * 4;
    file.bfType = 0x4d42; file.bfOffBits = sizeof(file) + sizeof(info); file.bfSize = file.bfOffBits + info.biSizeImage;
    std::vector<uint8_t> data(file.bfSize);
    memcpy(data.data(), &file, sizeof(file)); memcpy(data.data() + sizeof(file), &info, sizeof(info));
    for (size_t i = file.bfOffBits; i < data.size(); i += 4) {
        data[i] = 30; data[i + 1] = 80; data[i + 2] = 200; data[i + 3] = 255;
    }
    return data;
}
int main() {
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    check(SUCCEEDED(com));
    for (auto size : {std::pair<int, int>{32, 16}, {1, 24}}) {
        auto image = decode_artwork(bitmap(size.first, size.second));
        check(bool(image));
        check(image->cover.header.w == 216 && image->cover.header.h == 216);
        check(image->background.header.w == 1280 && image->background.header.h == 452);
        check(image->cover_pixels[0] == 30 && image->cover_pixels[1] == 80 && image->cover_pixels[2] == 200);
        check(image->background_pixels[0] == std::lround(30 * .27 + 0x21 * .73));
        check(image->background_pixels[1] == std::lround(80 * .27 + 0x1a * .73));
        check(image->background_pixels[2] == std::lround(200 * .27 + 0x10 * .73));
        check(image->background.data == image->background_pixels.data());
    }
    check(!decode_artwork({1, 2, 3, 4}));
    check(!decode_artwork(std::vector<uint8_t>(4 * 1024 * 1024 + 1)));
    CoUninitialize();
    std::puts("封面解码、横竖裁切、背景尺寸、色序、压暗与错误图片检查通过");
}
