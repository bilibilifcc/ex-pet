#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

// Input lengths count mono samples. Output needs 2 * max(counts) samples.
// While the bell is audible, duck speech without stopping the voice stream.
inline void mix_stereo(int16_t *stereo, const int16_t *speech, size_t voice_count,
                       const int16_t *bell, size_t bell_count) {
    for (size_t i = 0; i < std::max(voice_count, bell_count); ++i) {
        int value = i < voice_count ? speech[i] : 0;
        if (i < bell_count) value = value / 3 + bell[i];
        stereo[2 * i] = stereo[2 * i + 1] = int16_t(std::clamp(value, -32768, 32767));
    }
}
