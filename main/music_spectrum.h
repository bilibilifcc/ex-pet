#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

// 仅由音乐任务使用；工作区由调用方放入 PSRAM，不在音频热路径分配内存。
class MusicSpectrum {
public:
    static constexpr size_t size = 1024;
    static constexpr size_t workspace_bytes = 5 * size * sizeof(float);
    void init(void *workspace);
    void reset(uint32_t rate);
    bool push(const int16_t *samples, size_t count, std::array<uint8_t, 32> &bars);
private:
    void analyze(std::array<uint8_t, 32> &bars);
    float *ring = nullptr, *window, *real, *imag, *twiddle_real, *twiddle_imag;
    size_t cursor = 0, filled = 0, pending = 0, hop = 1764;
    uint16_t edges[33]{};
    float reference_db = -30;
};
