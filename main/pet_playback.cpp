#include "pet_playback.h"
#include "pet_codec.h"
#include "pet_audio_stream.h"
#include "battery.h"
#include "esp_system.h"
#include "esp_attr.h"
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
    SystemPowerCommand power = SystemPowerCommand::Restart;
};
pet_audio::Stream *speech_stream;
size_t speech_offset;
bool output_open;
std::mutex state_lock;
SystemPowerState power_state;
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
    while (true) {
        Command c;
        if (xQueueReceive(queue, &c, speech_stream ? 0 : portMAX_DELAY) == pdTRUE) {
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
                if (pet_codec_open(24000) != ESP_OK) {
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

