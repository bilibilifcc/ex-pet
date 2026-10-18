#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// BGRA 图像的可分离高斯卷积，边缘采用钳制采样；仅在换歌时执行。
inline bool gaussian_blur_bgra(std::vector<uint8_t> &pixels, int width, int height, double sigma) {
    if (width <= 0 || height <= 0 || pixels.size() != size_t(width) * height * 4 ||
        !std::isfinite(sigma) || sigma <= 0 || sigma > 32) return false;
    int radius = int(std::ceil(3 * sigma));
    std::vector<double> kernel(radius * 2 + 1);
    double total = 0;
    for (int x = -radius; x <= radius; ++x) total += kernel[x + radius] = std::exp(-x * x / (2 * sigma * sigma));
    for (auto &value : kernel) value /= total;
    std::vector<float> horizontal(pixels.size());
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        for (int channel = 0; channel < 3; ++channel) {
            double value = 0;
            for (int k = -radius; k <= radius; ++k)
                value += pixels[(size_t(y) * width + std::clamp(x + k, 0, width - 1)) * 4 + channel] * kernel[k + radius];
            horizontal[(size_t(y) * width + x) * 4 + channel] = float(value);
        }
    }
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        for (int channel = 0; channel < 3; ++channel) {
            double value = 0;
            for (int k = -radius; k <= radius; ++k)
                value += horizontal[(size_t(std::clamp(y + k, 0, height - 1)) * width + x) * 4 + channel] * kernel[k + radius];
            pixels[(size_t(y) * width + x) * 4 + channel] = uint8_t(std::clamp(int(std::lround(value)), 0, 255));
        }
        pixels[(size_t(y) * width + x) * 4 + 3] = 255;
    }
    return true;
}
