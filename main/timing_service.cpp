#include "timing_service.h"
#include "apps/timing_app.h"
#include "timing_wave.h"
#include "display_power.h"
#include "pet_audio_stream.h"
#include "pet_playback.h"
#include "storage.h"
#include "esp_log.h"
#include "timing_store.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <sys/stat.h>

namespace {
using timing::Stats;
using timing::Bell;
using pet_audio::Stream;
constexpr const char *tag = "timing";
TaskHandle_t task;
std::atomic<bool> healthy{false};
std::mutex stats_mutex;
Stats pending;
constexpr uint32_t save_flag = 1;
struct Lease {
    bool held = storage_acquire();
    ~Lease() { if (held) storage_release(); }
};

timing::Store store("/sdcard/timing/stats0.bin", "/sdcard/timing/stats1.bin");

bool restore(Stats &stats) {
    Lease lease;
    if (!lease.held) return false;
    if (mkdir("/sdcard/timing", 0775) != 0 && errno != EEXIST) return false;
    return store.restore(stats);
}

bool persist(const Stats &stats) {
    Lease lease;
    return lease.held && store.persist(stats);
}

Stream *read_bell(const char *path) {
    Lease lease;
    if (!lease.held) return nullptr;
    FILE *f = fopen(path, "rb");
    if (!f) return nullptr;
    long length = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *bytes = nullptr;
    if (length > 0 && length <= 2 * 1024 * 1024 && !fseek(f, 0, SEEK_SET))
        bytes = static_cast<uint8_t *>(heap_caps_malloc(length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    const bool read = bytes && fread(bytes, 1, length, f) == size_t(length);
    fclose(f);
    const auto wave = read ? timing::Wave::parse(bytes, length) : timing::Wave{};
    auto *stream = wave.pcm ? Stream::create(1, wave.samples() * 2) : nullptr;
    if (stream) wave.convert(reinterpret_cast<int16_t *>(stream->data));
    else ESP_LOGW(tag, "无法播放 %s，使用内置提示音", path);
    heap_caps_free(bytes);
    return stream;
}

Stream *chime(Bell bell) {
    constexpr int samples = 19200;
    Stream *stream = Stream::create(1, samples * 2);
    if (!stream) return nullptr;
    auto *out = reinterpret_cast<int16_t *>(stream->data);
    constexpr float notes[][2] = {{784, 587}, {587, 784}, {659, 988}};
    for (int i = 0; i < samples; ++i) {
        float sample = 0;
        for (int j = 0; j < 2; ++j) {
            const float t = (i - j * 6000) / 24000.f;
            if (t >= 0) sample += sinf(6.2831853f * notes[int(bell)][j] * t) *
                std::min(1.f, t * 120.f) * expf(-10.f * t);
        }
        out[i] = int16_t(sample * 13500);
    }
    return stream;
}

void play(Bell bell) {
    const char *paths[] = {"/sdcard/musics/work_end.wav", "/sdcard/musics/break_end.wav",
                           "/sdcard/musics/timer_end.wav"};
    auto *stream = read_bell(paths[int(bell)]);
    if (!stream) stream = chime(bell);
    if (!stream) { ESP_LOGW(tag, "提示音内存不足"); return; }
    stream->received.store(stream->total);
    stream->committed.store(true);
    if (!pet_playback_alert(stream)) ESP_LOGW(tag, "提示音入队失败");
    stream->release();
}

void worker(void *) {
    while (true) {
        uint32_t flags = 0;
        xTaskNotifyWait(0, UINT32_MAX, &flags, portMAX_DELAY);
        if (flags & save_flag) {
            Stats snapshot;
            { std::lock_guard<std::mutex> lock(stats_mutex); snapshot = pending; }
            healthy.store(persist(snapshot));
            if (!healthy.load()) ESP_LOGW(tag, "统计暂存于内存");
        }
        for (Bell bell : {Bell::WorkEnd, Bell::BreakEnd, Bell::TimerEnd})
            if (flags & (2u << int(bell))) play(bell);
    }
}
void save(const Stats &stats) {
    if (!task) return;
    { std::lock_guard<std::mutex> lock(stats_mutex); pending = stats; }
    xTaskNotify(task, save_flag, eSetBits);
}
void ring(Bell bell) {
    if (task) xTaskNotify(task, 2u << int(bell), eSetBits);
}
} // namespace

void timing_service_start() {
    Stats stats;
    const bool loaded = restore(stats);
    ESP_LOGI(tag, "TIMING SD storage: %s", loaded ? "ready" : "unavailable");
    if (xTaskCreateWithCaps(worker, "timing_io", 8192, nullptr, 4, &task,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(tag, "统计保存和提示音任务启动失败");
        task = nullptr;
    }
    healthy.store(loaded && task);
    timing_app_configure({stats, save, ring, [] { return healthy.load(); }, display_power_timing_active});
}
