#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <vector>
#include <cmath>

struct AlbumPalette { uint32_t dominant = 0x25473f, accent = 0xacf1ca; };
inline uint32_t blend_rgb(uint32_t first, uint32_t second, double fraction) {
    uint32_t result = 0;
    for (int shift : {16, 8, 0}) {
        int value = int(std::lround(((first >> shift) & 255) * fraction + ((second >> shift) & 255) * (1 - fraction)));
        result |= uint32_t(std::clamp(value, 0, 255)) << shift;
    }
    return result;
}
inline AlbumPalette album_palette(const std::vector<uint8_t> &pixels) {
    struct Bucket { double weight = 0, red = 0, green = 0, blue = 0; };
    std::array<Bucket, 512> buckets{};
    uint64_t neutral_red = 0, neutral_green = 0, neutral_blue = 0, opaque_count = 0;
    for (size_t i = 0; i + 3 < pixels.size(); i += 4 * 7) {
        int blue = pixels[i], green = pixels[i + 1], red = pixels[i + 2];
        if (pixels[i + 3] < 128) continue;
        neutral_red += red; neutral_green += green; neutral_blue += blue; ++opaque_count;
        int maximum = std::max({red, green, blue}), minimum = std::min({red, green, blue});
        if (pixels[i + 3] < 128 || maximum < 45 || maximum - minimum < 20) continue;
        double saturation = double(maximum - minimum) / maximum;
        double weight = 0.3 + saturation;
        auto &bucket = buckets[(red >> 5) * 64 + (green >> 5) * 8 + (blue >> 5)];
        bucket.weight += weight;
        bucket.red += red * weight; bucket.green += green * weight; bucket.blue += blue * weight;
    }
    auto best = std::max_element(buckets.begin(), buckets.end(), [](const Bucket &a, const Bucket &b) { return a.weight < b.weight; });
    if (!opaque_count) return {};
    AlbumPalette result;
    if (best->weight == 0) {
        result.dominant = (uint32_t(neutral_red / opaque_count) << 16) | (uint32_t(neutral_green / opaque_count) << 8) | uint32_t(neutral_blue / opaque_count);
    } else result.dominant = (uint32_t(std::lround(best->red / best->weight)) << 16) |
                            (uint32_t(std::lround(best->green / best->weight)) << 8) | uint32_t(std::lround(best->blue / best->weight));
    // 主色保留色相并混入白色，让暗底上的高亮文字不随封面变得过暗。
    for (double original = 0.6; original >= 0; original -= 0.05) {
        result.accent = blend_rgb(result.dominant, 0xffffff, original);
        double brightness = ((result.accent >> 16) & 255) * 0.2126 + ((result.accent >> 8) & 255) * 0.7152 + (result.accent & 255) * 0.0722;
        if (brightness >= 175) break;
    }
    return result;
}
