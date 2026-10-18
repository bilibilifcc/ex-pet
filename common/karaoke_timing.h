#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

struct KaraokeSegment {
    double start_ms;
    double end_ms;
    float left;
    float right;
};

// 使用绝对播放时间计算覆盖宽度，暂停与向后拖动不会继承旧动画进度。
inline float karaoke_highlight_width(const std::vector<KaraokeSegment> &segments, double position_ms) {
    float width = 0;
    for (const auto &segment : segments) {
        if (position_ms < segment.start_ms) continue;
        double duration = segment.end_ms - segment.start_ms;
        double fraction = duration > 0 ? std::clamp((position_ms - segment.start_ms) / duration, 0.0, 1.0) : 1.0;
        width = std::max(width, segment.left + (segment.right - segment.left) * (float)fraction);
    }
    return width;
}

inline double karaoke_playback_position(double sampled_ms, double elapsed_ms, bool playing, double rate, double duration_ms) {
    double position = sampled_ms + (playing ? std::max(0.0, elapsed_ms) * rate : 0.0);
    return std::max(0.0, duration_ms > 0 ? std::min(position, duration_ms) : position);
}
