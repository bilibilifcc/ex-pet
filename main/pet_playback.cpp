#include "pet_playback.h"
#include "pet_codec.h"
#include "pcm_mix.h"
#include "pet_audio_stream.h"
#include "battery.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "nvs.h"
#include <atomic>
#include "storage.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/idf_additions.h"
#include <algorithm>
#include <mutex>
#include <string>

namespace {
struct Command {
    pet_audio::Stream *speech = nullptr;
    bool system_power = false;
    bool volume_wake = false;
    bool alert = false;
    SystemPowerCommand power = SystemPowerCommand::Restart;
};
pet_audio::Stream *speech_stream;
size_t speech_offset;
pet_audio::Stream *alarm_stream, *next_alarm;
size_t alarm_offset;
bool output_open;
std::mutex state_lock;
SystemPowerState power_state;
AudioVolume volume;
std::atomic<int> pending_volume{-1};
int saved_volume = AudioVolume::initial;

void restore_volume() {
    nvs_handle_t nvs;
    if (nvs_open("pet_audio", NVS_READONLY, &nvs) != ESP_OK) return;
    uint8_t value;
    if (nvs_get_u8(nvs, "volume", &value) == ESP_OK && AudioVolume::valid(value))
        volume.percent = saved_volume = value;
    nvs_close(nvs);
}
void save_volume(int value) {
    if (saved_volume == value) return;
    nvs_handle_t nvs;
    esp_err_t ret = nvs_open("pet_audio", NVS_READWRITE, &nvs);
    if (ret == ESP_OK) {
        ret = nvs_set_u8(nvs, "volume", uint8_t(value));
        if (ret == ESP_OK) ret = nvs_commit(nvs);
        nvs_close(nvs);
    }
    std::lock_guard<std::mutex> guard(state_lock);
    if (ret == ESP_OK) saved_volume = value;
    if (volume.percent == value) volume.save_failed = ret != ESP_OK;
}
QueueHandle_t queue;
TaskHandle_t worker_task;
// One 2048-byte mono PCM block expanded to two I2S channels.
EXT_RAM_BSS_ATTR int16_t stereo[2048];

void finish_alarm() {
    alarm_stream->release();
    alarm_stream = next_alarm;
    next_alarm = nullptr;
    alarm_offset = 0;
}

void stop(bool all = false) {
    if (all) while (alarm_stream) finish_alarm();
    if (speech_stream) {
        if (speech_stream->state.load() != pet_audio::State::Complete && speech_stream->state.load() != pet_audio::State::Failed) {
            speech_stream->aborted.store(true);
            speech_stream->state.store(pet_audio::State::Stopped);
        }
        speech_stream->release(); speech_stream = nullptr;
    }
    speech_offset = 0;
    if (!alarm_stream) { pet_codec_close(); output_open = false; }
}

void power_command(SystemPowerCommand action) {
    // Stop I2S before powering down. Active file transfers retain their SD leases.
    stop(true);
    esp_err_t ret = storage_begin_system_stop();
    std::string error;
    if (ret == ESP_ERR_INVALID_STATE) error = "系统正在停止";
    else if (ret != ESP_OK) error = "文件正在传输，请完成后重试";
    else {
        if (action == SystemPowerCommand::Restart) {
            ESP_LOGI("system_power", "用户请求重启，音频和本地存储访问已停止");
            vTaskDelay(pdMS_TO_TICKS(150));
            esp_restart();
        }
        ret = battery_power_off();
        if (ret == ESP_OK) {
            // Normally the PMIC removes power before this delay can finish.
            vTaskDelay(pdMS_TO_TICKS(2000));
            ret = ESP_ERR_TIMEOUT;
            error = "关机指令已发送，但设备仍在运行";
        } else error = "关机失败，请检查电源管理芯片后重试";
        storage_cancel_system_stop();
    }
    ESP_LOGW("system_power", "%s (%s)", error.c_str(), esp_err_to_name(ret));
    std::lock_guard<std::mutex> guard(state_lock);
    power_state.pending = false;
    power_state.message = error;
}

void worker(void *) {
    int level = saved_volume;
    int64_t save_at = 0;
    while (true) {
        Command c;
        const TickType_t wait = (speech_stream || alarm_stream) ? 0 : save_at ? pdMS_TO_TICKS(100) : portMAX_DELAY;
        const bool received_command = xQueueReceive(queue, &c, wait) == pdTRUE;
        const int requested = pending_volume.exchange(-1);
        if (requested >= 0) {
            level = requested;
            save_at = esp_timer_get_time() + 750000;
            if (output_open && pet_codec_set_volume(level) != ESP_OK) {
                if (speech_stream) speech_stream->state.store(pet_audio::State::Failed);
                stop(true);
                std::lock_guard<std::mutex> guard(state_lock);
                volume.output_failed = true;
            }
        }
        // Coalesce drag events. Avoid flash writes while I2S is feeding the speaker.
        if (save_at && (c.system_power || (!speech_stream && !alarm_stream && esp_timer_get_time() >= save_at))) {
            save_volume(level);
            save_at = 0;
        }
        if (received_command && !c.volume_wake) {
            if (c.system_power) power_command(c.power);
            else if (c.alert) {
                if (!alarm_stream) alarm_stream = c.speech;
                else if (!next_alarm) next_alarm = c.speech;
                else c.speech->release();
            } else {
                stop();
                speech_stream = c.speech;
            }
        }
        if (!speech_stream && !alarm_stream) continue;
        auto *stream = speech_stream;
        const size_t received = stream ? stream->received.load(std::memory_order_acquire) : 0;
        if (stream && (stream->aborted.load() || (!stream->committed.load() &&
                uint32_t(uint32_t(esp_timer_get_time() / 1000) - stream->touched_ms.load()) > pet_audio::receive_timeout_ms))) {
            stream->aborted.store(true);
            stop();
            continue;
        }
        const bool ready = stream && (received >= pet_audio::prebuffer_bytes || received == stream->total);
        if (!output_open && (ready || alarm_stream)) {
            if (pet_codec_open(24000, level) != ESP_OK) {
                std::lock_guard<std::mutex> guard(state_lock);
                volume.output_failed = true;
                if (stream) { stream->state.store(pet_audio::State::Failed); stream->aborted.store(true); }
                stop(true);
                continue;
            }
            output_open = true;
        }
        if (ready && stream->state.load() == pet_audio::State::Buffering) {
            stream->state.store(pet_audio::State::Playing);
            ESP_LOGI("pet_audio", "开始流式播放：buffered=%u total=%u", unsigned(received), unsigned(stream->total));
        }
        // Mix into the same I2S block. A timer must neither abort a spoken
        // reply nor be cancelled by a pet_stop command from the desktop.
        const size_t voice = ready ? std::min(size_t(2048), received - speech_offset) : 0;
        const size_t alert = alarm_stream ? std::min(size_t(2048), alarm_stream->total - alarm_offset) : 0;
        const size_t bytes = std::max(voice, alert);
        if (bytes) {
            const auto *a = voice ? reinterpret_cast<const int16_t *>(stream->data + speech_offset) : nullptr;
            const auto *b = alert ? reinterpret_cast<const int16_t *>(alarm_stream->data + alarm_offset) : nullptr;
            mix_stereo(stereo, a, voice / 2, b, alert / 2);
            if (pet_codec_write(stereo, bytes * 2) != ESP_OK) {
                if (stream) { stream->state.store(pet_audio::State::Failed); stream->aborted.store(true); }
                stop(true);
                continue;
            }
            if (voice) { speech_offset += voice; stream->played.store(speech_offset); }
            alarm_offset += alert;
            if (alarm_stream && alarm_offset == alarm_stream->total) {
                finish_alarm();
                if (!stream && !alarm_stream) stop();
            }
        }
        if (!voice && stream && speech_offset == stream->total && stream->committed.load()) {
            stream->state.store(pet_audio::State::Complete);
            stop();
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}
} // namespace

esp_err_t pet_playback_start() {
    restore_volume();
    queue = xQueueCreate(8, sizeof(Command));
    if (!queue) return ESP_ERR_NO_MEM;
    if (xTaskCreateWithCaps(worker, "pet_playback", 12288, nullptr, 5, &worker_task,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vQueueDelete(queue);
        queue = nullptr;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
bool pet_volume_snapshot(AudioVolume &state) {
    if (!queue) return false;
    std::lock_guard<std::mutex> guard(state_lock);
    state = volume;
    return true;
}
bool pet_volume_set(int percent) {
    if (!queue || !AudioVolume::valid(percent)) return false;
    std::lock_guard<std::mutex> guard(state_lock);
    if (power_state.pending) return false;
    if (volume.percent == percent && !volume.save_failed && !volume.output_failed) return true;
    volume = {percent, false, false};
    // Only wake the worker for the first outstanding update. A full queue already wakes it.
    if (pending_volume.exchange(percent) < 0) {
        Command c{};
        c.volume_wake = true;
        xQueueSend(queue, &c, 0);
    }
    return true;
}
bool pet_playback_stop() {
    Command c{};
    return queue && xQueueSend(queue, &c, 0) == pdTRUE;
}
bool pet_playback_request_power(SystemPowerCommand action) {
    if (action != SystemPowerCommand::Restart && action != SystemPowerCommand::Shutdown) return false;
    std::lock_guard<std::mutex> guard(state_lock);
    if (!queue || power_state.pending) return false;
    Command c{}; c.system_power = true; c.power = action;
    if (xQueueSend(queue, &c, 0) != pdTRUE) return false;
    power_state.pending = true;
    power_state.message.clear();
    return true;
}
bool pet_playback_power_snapshot(SystemPowerState &snapshot) {
    BatteryState battery;
    battery_snapshot(battery);
    std::lock_guard<std::mutex> guard(state_lock);
    snapshot = power_state;
    snapshot.shutdown_available = battery.available;
    return true;
}
static bool enqueue(pet_audio::Stream *stream, bool alert) {
    if (!stream || !queue) return false;
    stream->retain();
    Command c{}; c.speech = stream; c.alert = alert;
    if (xQueueSend(queue, &c, 0) == pdTRUE) return true;
    stream->release(); return false;
}
bool pet_playback_stream(pet_audio::Stream *stream) { return enqueue(stream, false); }
bool pet_playback_alert(pet_audio::Stream *stream) {
    return stream && stream->committed.load() && stream->received.load() == stream->total && enqueue(stream, true);
}
uint32_t pet_playback_stack_free() {
    return worker_task ? uxTaskGetStackHighWaterMark(worker_task) : 0;
}
