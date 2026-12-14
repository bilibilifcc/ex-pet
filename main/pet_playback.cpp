#include "pet_playback.h"
#include "pet_codec.h"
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
    SystemPowerCommand power = SystemPowerCommand::Restart;
};
pet_audio::Stream *speech_stream;
size_t speech_offset;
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

void stop() {
    if (speech_stream) {
        if (speech_stream->state.load() != pet_audio::State::Complete && speech_stream->state.load() != pet_audio::State::Failed) {
            speech_stream->aborted.store(true);
            speech_stream->state.store(pet_audio::State::Stopped);
        }
        speech_stream->release(); speech_stream = nullptr;
    }
    speech_offset = 0;
    pet_codec_close(); output_open = false;
}

void power_command(SystemPowerCommand action) {
    // Stop I2S before powering down. Active file transfers retain their SD leases.
    stop();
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
        const TickType_t wait = speech_stream ? 0 : save_at ? pdMS_TO_TICKS(100) : portMAX_DELAY;
        const bool received_command = xQueueReceive(queue, &c, wait) == pdTRUE;
        const int requested = pending_volume.exchange(-1);
        if (requested >= 0) {
            level = requested;
            save_at = esp_timer_get_time() + 750000;
            if (output_open && pet_codec_set_volume(level) != ESP_OK) {
                speech_stream->state.store(pet_audio::State::Failed);
                stop();
                std::lock_guard<std::mutex> guard(state_lock);
                volume.output_failed = true;
            }
        }
        // Coalesce drag events. Avoid flash writes while I2S is feeding the speaker.
        if (save_at && (c.system_power || (!speech_stream && esp_timer_get_time() >= save_at))) {
            save_volume(level);
            save_at = 0;
        }
        if (received_command && !c.volume_wake) {
            if (c.system_power) power_command(c.power);
            else {
                stop();
                speech_stream = c.speech;
            }
        }
        if (speech_stream) {
            auto *stream = speech_stream;
            const size_t received = stream->received.load(std::memory_order_acquire);
            if (stream->aborted.load() || (!stream->committed.load() &&
                    uint32_t(uint32_t(esp_timer_get_time() / 1000) - stream->touched_ms.load()) > pet_audio::receive_timeout_ms)) {
                stream->aborted.store(true); stop();
            } else if (!output_open && (received >= pet_audio::prebuffer_bytes || received == stream->total)) {
                if (pet_codec_open(24000, level) != ESP_OK) {
                    std::lock_guard<std::mutex> guard(state_lock);
                    volume.output_failed = true;
                    stream->state.store(pet_audio::State::Failed); stream->aborted.store(true); stop();
                } else {
                    output_open = true; stream->state.store(pet_audio::State::Playing);
                    ESP_LOGI("pet_audio", "开始流式播放：buffered=%u total=%u", unsigned(received), unsigned(stream->total));
                }
            } else if (output_open && received > speech_offset) {
                const size_t bytes = std::min(size_t(2048), received - speech_offset);
                auto *out = stereo;
                const auto *mono = reinterpret_cast<const int16_t *>(stream->data + speech_offset);
                for (size_t i = 0; i < bytes / 2; ++i) out[i * 2] = out[i * 2 + 1] = mono[i];
                if (pet_codec_write(out, bytes * 2) != ESP_OK) {
                    stream->state.store(pet_audio::State::Failed); stream->aborted.store(true); stop();
                } else {
                    speech_offset += bytes;
                    stream->played.store(speech_offset);
                }
            } else if (speech_offset == stream->total && stream->committed.load()) {
                stream->state.store(pet_audio::State::Complete); stop();
            }
            vTaskDelay(pdMS_TO_TICKS(2));
        }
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
bool pet_playback_stream(pet_audio::Stream *stream) {
    if (!stream || !queue) return false;
    stream->retain();
    Command c{}; c.speech = stream;
    if (xQueueSend(queue, &c, 0) == pdTRUE) return true;
    stream->release(); return false;
}
uint32_t pet_playback_stack_free() {
    return worker_task ? uxTaskGetStackHighWaterMark(worker_task) : 0;
}
