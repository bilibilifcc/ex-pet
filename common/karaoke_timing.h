#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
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

// Keep the displayed clock monotonic across late media samples. A sustained
// backwards jump is treated as a seek; a single stale packet cannot undo text.
class KaraokeProgressGuard {
public:
    static constexpr double seek_threshold_ms = 1500;
    static constexpr uint32_t seek_confirm_ms = 600;

    void sample(double position_ms, uint32_t tick, bool playing, double rate, bool reset = false) {
        if (reset || !initialized_) {
            high_water_ms_ = position_ms;
            initialized_ = true;
            pending_ = false;
            return;
        }
        if (position_ms >= high_water_ms_) {
            pending_ = false;
            return;
        }
        if (pending_) {
            double expected = candidate_ms_ + (playing ? double(uint32_t(tick - candidate_tick_)) * rate : 0);
            // Confirm only a continuous run at the new location, within 500ms
            // of its expected clock. A gap over 1s starts a fresh confirmation.
            if (uint32_t(tick - candidate_tick_) <= 1000 && std::abs(position_ms - expected) <= 500) {
                candidate_ms_ = position_ms;
                candidate_tick_ = tick;
                if (uint32_t(tick - pending_since_) >= seek_confirm_ms) {
                    high_water_ms_ = position_ms;
                    pending_ = false;
                }
                return;
            }
            pending_ = false;
        }
        if (high_water_ms_ - position_ms >= seek_threshold_ms) {
            pending_ = true;
            pending_since_ = candidate_tick_ = tick;
            candidate_ms_ = position_ms;
        }
    }

    double display(double position_ms, double duration_ms = 0) {
        high_water_ms_ = initialized_ ? std::max(high_water_ms_, position_ms) : position_ms;
        if (duration_ms > 0) high_water_ms_ = std::min(high_water_ms_, duration_ms);
        initialized_ = true;
        return high_water_ms_;
    }

    void cancel_pending_seek() { pending_ = false; }

private:
    bool initialized_ = false, pending_ = false;
    double high_water_ms_ = 0, candidate_ms_ = 0;
    uint32_t pending_since_ = 0, candidate_tick_ = 0;
};
