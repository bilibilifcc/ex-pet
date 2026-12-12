#pragma once
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <new>

namespace pet_audio {
constexpr size_t chunk_bytes = 8192, window_chunks = 4;
constexpr size_t prebuffer_bytes = 12288;
constexpr size_t max_bytes = 24000 * 2 * 40; // 24 kHz mono s16le, 40 seconds
constexpr uint32_t receive_timeout_ms = 10000;
enum class State { Buffering, Playing, Complete, Stopped, Failed };
inline const char *state_name(State state) {
    switch (state) {
    case State::Buffering: return "buffering";
    case State::Playing: return "playing";
    case State::Complete: return "complete";
    case State::Stopped: return "stopped";
    default: return "failed";
    }
}
// Session and audio worker each hold a reference. A clean committed disconnect
// releases the session reference without cutting playback short.
class Stream {
    std::atomic<unsigned> references{1};
    explicit Stream(uint32_t stream_id, size_t bytes) : id(stream_id), total(bytes) {}
    ~Stream() { heap_caps_free(data); }
public:
    const uint32_t id;
    const size_t total;
    uint8_t *data = nullptr;
    std::atomic<size_t> received{0}, played{0};
    std::atomic<bool> committed{false}, aborted{false};
    std::atomic<State> state{State::Buffering};
    std::atomic<uint32_t> touched_ms{0};
    static Stream *create(uint32_t id, size_t bytes) {
        if (!id || !bytes || bytes % 2 || bytes > max_bytes) return nullptr;
        auto *stream = new(std::nothrow) Stream(id, bytes);
        if (!stream) return nullptr;
        stream->data = static_cast<uint8_t *>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!stream->data) { delete stream; return nullptr; }
        stream->touched_ms.store(uint32_t(esp_timer_get_time() / 1000));
        return stream;
    }
    void retain() { references.fetch_add(1, std::memory_order_relaxed); }
    void release() { if (references.fetch_sub(1, std::memory_order_acq_rel) == 1) delete this; }
};
} // namespace pet_audio
