#pragma once
#include <algorithm>
#include <cstdint>

namespace timing {
constexpr uint32_t minute = 60000;
enum class Bell { WorkEnd, BreakEnd, TimerEnd };
struct Stats {
    uint64_t cycles = 0, work_ms = 0, break_ms = 0;
};
struct Events {
    bool phase_changed = false, timer_finished = false;
};

// Advance by elapsed monotonic time. No dependency on the wall clock, NTP,
// display refresh rate or the number of missed UI ticks.
struct Session {
    Stats totals;
    int period = 30, work = 25, duration = 5;
    bool focus = false, resting = false, counting = false, timer_started = false, watching = false;
    uint32_t phase_ms = 0, remaining = 5 * minute;
    uint64_t elapsed = 0;

    void set_work(int minutes) {
        work = std::clamp(minutes / 5 * 5, 5, period - 5);
    }
    void set_period(int minutes) {
        period = std::clamp(minutes / 5 * 5, 10, 60);
        set_work(work);
    }
    void start_focus() {
        focus = true;
        resting = false;
        phase_ms = work * minute;
    }
    void set_duration(int minutes) {
        duration = std::clamp(minutes, 1, 60);
        remaining = duration * minute;
        timer_started = counting = false;
    }
    void start_timer() {
        if (!remaining) remaining = duration * minute;
        timer_started = counting = true;
    }
    bool active() const {
        return focus || watching || elapsed || (timer_started && remaining);
    }
    void stop_all() {
        focus = resting = watching = false;
        elapsed = phase_ms = 0;
        set_duration(duration);
    }

    Events advance(uint32_t ms) {
        Events events;
        if (watching) elapsed += ms;
        if (counting) {
            remaining -= std::min(ms, remaining);
            if (!remaining) {
                counting = false;
                events.timer_finished = true;
            }
        }
        while (focus && ms) {
            const uint32_t part = std::min(ms, phase_ms);
            (resting ? totals.break_ms : totals.work_ms) += part;
            ms -= part;
            phase_ms -= part;
            if (!phase_ms) {
                if (resting) ++totals.cycles;
                resting = !resting;
                phase_ms = (resting ? period - work : work) * minute;
                events.phase_changed = true;
            }
        }
        return events;
    }
};
} // namespace timing
