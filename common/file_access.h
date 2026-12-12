#pragma once
#include <atomic>
#include <cstdint>
#ifdef ESP_PLATFORM
#include "esp_random.h"
#include "esp_timer.h"
#else
#include <chrono>
#include <random>
#endif

// The display is the only place that can open a management window.
namespace file_access {
inline std::atomic<uint32_t> pin{0}, deadline{0}, failures{0};
inline uint32_t now() {
#ifdef ESP_PLATFORM
    return uint32_t(esp_timer_get_time() / 1000);
#else
    using namespace std::chrono;
    return uint32_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
#endif
}
inline uint32_t code() {
    auto p = pin.load();
    if (p && int32_t(now() - deadline.load()) >= 0) {
        pin.compare_exchange_strong(p, 0);
        return 0;
    }
    return p;
}
inline void toggle() {
    if (code()) { pin.store(0); return; }
#ifdef ESP_PLATFORM
    auto seed = esp_random();
#else
    auto seed = std::random_device{}();
#endif
    failures.store(0);
    deadline.store(now() + 600000);
    pin.store(100000 + seed % 900000);
}
inline bool accept(uint32_t value) {
    auto current = code();
    if (!current || !value) return false;
    if (value == current) return true;
    if (++failures >= 5) pin.compare_exchange_strong(current, 0);
    return false;
}
}
