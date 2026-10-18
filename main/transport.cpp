#include "transport.h"
#include "wire_protocol.h"
#include "lyrics_ui.h"
#include "storage.h"
#include "driver/usb_serial_jtag.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include <cmath>

static bool ready;
static std::string active_id;
static int64_t last_sync;
static bool online;

static bool valid_number(const cJSON *object, const char *key, double low, double high) {
    const auto *value = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsNumber(value) && std::isfinite(value->valuedouble) && value->valuedouble >= low && value->valuedouble <= high;
}
static bool valid_string(const cJSON *object, const char *key, size_t max_length) {
    const auto *value = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(value) && strlen(value->valuestring) <= max_length;
}
static bool valid_state(const cJSON *state, bool timeline) {
    const auto *track = cJSON_GetObjectItemCaseSensitive(state, "track");
    if (!cJSON_IsObject(state) || !cJSON_IsObject(track) ||
        !valid_number(track, "position_ms", 0, 86400000) ||
        !valid_number(track, "duration_ms", 0, 86400000) ||
        !valid_number(track, "rate", 0, 8) || !valid_number(state, "offset_ms", -600000, 600000) ||
        !valid_string(track, "title", 2048) || !valid_string(track, "artist", 2048) || !valid_string(track, "status", 32)) return false;
    if (!timeline) return true;
    auto *lines = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(state, "lyrics"), "lines");
    if (!cJSON_IsArray(lines) || cJSON_GetArraySize(lines) > 2000) return false;
    double previous = -1;
    int word_count = 0;
    const cJSON *line;
    cJSON_ArrayForEach(line, lines) {
        if (!valid_number(line, "time_ms", 0, 86400000) || !valid_string(line, "text", 4096)) return false;
        double time = cJSON_GetObjectItemCaseSensitive(line, "time_ms")->valuedouble;
        if (time < previous) return false;
        previous = time;
        const auto *words = cJSON_GetObjectItemCaseSensitive(line, "words");
        if (!cJSON_IsArray(words)) return false;
        const cJSON *word;
        cJSON_ArrayForEach(word, words) {
            if (++word_count > 20000 || !valid_string(word, "text", 256) ||
                !valid_number(word, "start", 0, 86400000) || !valid_number(word, "end", 0, 86400000)) return false;
            if (cJSON_GetObjectItemCaseSensitive(word, "end")->valuedouble < cJSON_GetObjectItemCaseSensitive(word, "start")->valuedouble) return false;
        }
    }
    return true;
}
static void reply(double sequence, bool ok, const char *error = "") {
    auto *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "v", 1);
    cJSON_AddNumberToObject(root, "seq", sequence);
    cJSON_AddBoolToObject(root, "ok", ok);
    cJSON_AddStringToObject(root, "service", "LyricsP4");
    cJSON_AddBoolToObject(root, "fonts_ready", ready);
    cJSON_AddBoolToObject(root, "sd_usb_ready", storage_usb_ready());
    cJSON_AddNumberToObject(root, "sd_sectors", storage_sector_count());
    cJSON_AddStringToObject(root, "id", active_id.c_str());
    cJSON_AddStringToObject(root, "error", error);
    char *json = cJSON_PrintUnformatted(root);
    if (json) {
        auto frame = lyrics_wire::encode(json);
        usb_serial_jtag_write_bytes(frame.data(), frame.size(), pdMS_TO_TICKS(50));
        cJSON_free(json);
    }
    cJSON_Delete(root);
}
static void receive(const std::string &json) {
    const char *end = nullptr;
    auto *root = cJSON_ParseWithLengthOpts(json.c_str(), json.size() + 1, &end, true);
    if (!root) return;
    auto *seq = cJSON_GetObjectItemCaseSensitive(root, "seq");
    auto *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    if (!valid_number(root, "v", 1, 1) || !valid_number(root, "seq", 0, 2147483647) || !cJSON_IsString(type)) {
        cJSON_Delete(root); return;
    }
    double sequence = seq->valuedouble;
    if (!strcmp(type->valuestring, "hello")) reply(sequence, true);
    else if (!strcmp(type->valuestring, "timeline") || !strcmp(type->valuestring, "sync")) {
        bool timeline = !strcmp(type->valuestring, "timeline");
        auto *id = cJSON_GetObjectItemCaseSensitive(root, "id");
        auto *state = cJSON_GetObjectItemCaseSensitive(root, "state");
        if (!ready) reply(sequence, false, "fonts_missing");
        else if (!valid_string(root, "id", 64) || !id->valuestring[0] || !valid_state(state, timeline)) reply(sequence, false, "invalid_state");
        else if (!timeline && active_id != id->valuestring) reply(sequence, false, "need_timeline");
        else if (!lvgl_port_lock(1000)) reply(sequence, false, "ui_busy");
        else {
            lyrics_ui_apply(state, timeline);
            lvgl_port_unlock();
            if (timeline) active_id = id->valuestring;
            last_sync = esp_timer_get_time();
            online = true;
            reply(sequence, true);
        }
    } else reply(sequence, false, "unknown_type");
    cJSON_Delete(root);
}
static void worker(void *) {
    lyrics_wire::Decoder decoder;
    uint8_t bytes[512];
    int64_t last_byte = 0;
    while (true) {
        int count = usb_serial_jtag_read_bytes(bytes, sizeof(bytes), pdMS_TO_TICKS(50));
        int64_t now = esp_timer_get_time();
        if (count > 0) {
            if (now - last_byte > 2000000) decoder.reset();
            last_byte = now;
            decoder.feed(bytes, count, receive);
        }
        if (online && now - last_sync > 3000000 && lvgl_port_lock(100)) {
            lyrics_ui_disconnect();
            lvgl_port_unlock();
            online = false;
        }
        // 解码大时间轴后主动让出 CPU，保留 IDLE 与显示任务的执行机会。
        vTaskDelay(1);
    }
}
esp_err_t transport_start(bool fonts_ready) {
    ready = fonts_ready;
    usb_serial_jtag_driver_config_t cfg = {.tx_buffer_size = 2048, .rx_buffer_size = 16384};
    esp_err_t ret = usb_serial_jtag_driver_install(&cfg);
    if (ret != ESP_OK) return ret;
    if (xTaskCreate(worker, "lyrics_usb", 12288, nullptr, 4, nullptr) != pdPASS) return ESP_ERR_NO_MEM;
    ESP_LOGI("lyrics_usb", "板载 USB 串口已启用，协议 LYR1，字体状态=%s", ready ? "就绪" : "缺失");
    return ESP_OK;
}
