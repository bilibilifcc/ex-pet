#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace timing {
// Read RIFF chunks rather than assuming a 44-byte header. Editors may append
// metadata, pad odd-sized chunks or emit an extended PCM fmt block.
struct Wave {
    const uint8_t *pcm = nullptr;
    uint32_t rate = 0, frames = 0, channels = 0;
    static uint32_t u16(const uint8_t *p) { return p[0] | (uint32_t(p[1]) << 8); }
    static uint32_t u32(const uint8_t *p) { return u16(p) | (u16(p + 2) << 16); }

    static Wave parse(const uint8_t *bytes, size_t length) {
        if (length < 12 || memcmp(bytes, "RIFF", 4) || memcmp(bytes + 8, "WAVE", 4)) return {};
        const uint32_t size = u32(bytes + 4);
        if (size < 4 || size > length - 8) return {};
        length = size + 8;
        Wave result;
        for (size_t pos = 12; pos + 8 <= length;) {
            auto *chunk = bytes + pos;
            const uint32_t n = u32(chunk + 4);
            if (n > length - pos - 8) return {};
            if (!memcmp(chunk, "fmt ", 4)) {
                if (n < 16 || u16(chunk + 8) != 1 || u16(chunk + 22) != 16) return {};
                result.channels = u16(chunk + 10);
                result.rate = u32(chunk + 12);
                if (result.channels < 1 || result.channels > 2 || result.rate < 8000 ||
                    result.rate > 48000 || u16(chunk + 20) != result.channels * 2) return {};
            } else if (!memcmp(chunk, "data", 4)) {
                if (!result.rate || !n || n % (result.channels * 2)) return {};
                result.frames = n / (result.channels * 2);
                if (result.frames > result.rate * 10) return {};
                result.pcm = chunk + 8;
                return result;
            }
            pos += 8 + n + (n & 1);
        }
        return {};
    }

    uint32_t samples() const { return uint32_t(uint64_t(frames) * 24000 / rate); }
    int mono(uint32_t index) const {
        const auto *p = pcm + index * channels * 2;
        const int a = int16_t(u16(p));
        return channels == 1 ? a : (a + int16_t(u16(p + 2))) / 2;
    }
    void convert(int16_t *out) const {
        const uint32_t count = samples();
        uint32_t index = 0, phase = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const int a = mono(index);
            const int b = index + 1 < frames ? mono(index + 1) : a;
            out[i] = a + (b - a) * int(phase) / 24000;
            phase += rate;
            index += phase / 24000;
            phase %= 24000;
        }
    }
};
} // namespace timing
