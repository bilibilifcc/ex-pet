#include "music_spectrum.h"
#include <algorithm>
#include <cmath>

namespace { constexpr float pi = 3.14159265358979323846f; }

void MusicSpectrum::init(void *workspace) {
    ring = static_cast<float *>(workspace);
    window = ring + size; real = window + size; imag = real + size;
    twiddle_real = imag + size; twiddle_imag = twiddle_real + size / 2;
    for (size_t i = 0; i < size; ++i)
        window[i] = .5f - .5f * cosf(2 * pi * i / (size - 1));
    for (size_t i = 0; i < size / 2; ++i) {
        twiddle_real[i] = cosf(-2 * pi * i / size);
        twiddle_imag[i] = sinf(-2 * pi * i / size);
    }
}

void MusicSpectrum::reset(uint32_t rate) {
    cursor = filled = pending = 0;
    reference_db = -30;
    rate = std::clamp<uint32_t>(rate, 8000, 48000);
    hop = rate / 25; // 40ms 步进分析最近的窗口，持续接收 PCM，不在限流期直接跳过输入。
    // ERB 间距在低频保留足够分辨率；每段至少一个独立 bin，不重复低频柱。
    const float low = log1pf(40.0f / 229.0f);
    const float high = log1pf(std::min(16000.0f, rate * .48f) / 229.0f);
    for (size_t band = 0; band <= 32; ++band) {
        float frequency = 229 * expm1f(low + (high - low) * band / 32);
        unsigned bin = unsigned(lroundf(frequency * size / rate));
        unsigned lower = band ? edges[band - 1] + 1 : 1;
        edges[band] = std::clamp<unsigned>(bin, lower, size / 2 - (32 - band));
    }
}

bool MusicSpectrum::push(const int16_t *samples, size_t count, std::array<uint8_t, 32> &bars) {
    bool updated = false;
    if (!ring) return false;
    for (size_t i = 0; i < count; ++i) {
        ring[cursor] = samples[i] / 32768.0f;
        cursor = (cursor + 1) & (size - 1);
        if (filled < size) {
            if (++filled < size) continue;
        } else if (++pending < hop) continue;
        pending = 0;
        analyze(bars);
        updated = true;
    }
    return updated;
}

void MusicSpectrum::analyze(std::array<uint8_t, 32> &bars) {
    float mean = 0;
    for (size_t i = 0; i < size; ++i) mean += ring[i];
    mean /= size;
    for (size_t i = 0; i < size; ++i) {
        real[i] = (ring[(cursor + i) & (size - 1)] - mean) * window[i];
        imag[i] = 0;
    }
    for (size_t a = 1, b = 0; a < size; ++a) {
        size_t bit = size >> 1;
        for (; b & bit; bit >>= 1) b ^= bit;
        b ^= bit;
        if (a < b) { std::swap(real[a], real[b]); std::swap(imag[a], imag[b]); }
    }
    for (size_t length = 2; length <= size; length <<= 1) {
        const size_t step = size / length;
        for (size_t a = 0; a < size; a += length) {
            for (size_t b = 0; b < length / 2; ++b) {
                const size_t x = a + b, y = x + length / 2, t = b * step;
                const float wr = twiddle_real[t], wi = twiddle_imag[t];
                const float vr = real[y] * wr - imag[y] * wi;
                const float vi = real[y] * wi + imag[y] * wr;
                real[y] = real[x] - vr; imag[y] = imag[x] - vi;
                real[x] += vr; imag[x] += vi;
            }
        }
    }
    float db[32], strongest = -100;
    constexpr float normalization = 16.0f / (size * size);
    for (size_t band = 0; band < 32; ++band) {
        float power = 0;
        for (size_t bin = edges[band]; bin < edges[band + 1]; ++bin)
            power += real[bin] * real[bin] + imag[bin] * imag[bin];
        // 用平均功率消除高频宽频带仅因包含更多 bin 而显得偏高的问题。
        power *= normalization / (edges[band + 1] - edges[band]);
        db[band] = 10 * log10f(std::max(power, 1e-10f));
        strongest = std::max(strongest, db[band]);
    }
    // 全部频带共用参考值，强声立即压回、弱声缓慢恢复；安静时不无限放大噪声。
    reference_db = std::max({-30.0f, strongest, reference_db - .24f});
    for (size_t band = 0; band < 32; ++band) {
        float level = std::clamp((db[band] - reference_db + 42) / 42, 0.0f, 1.0f);
        bars[band] = uint8_t(lroundf(level * (.6f + .4f * level) * 100));
    }
}
