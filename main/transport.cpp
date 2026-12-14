#include "bulk_wire.h"
#include "transport.h"
#include "pet_service.h"
#include "wire_protocol.h"
#include "lyrics_ui.h"
#include "storage.h"
#include "music_transfer.h"
#include "pet_playback.h"
#include "esp_http_server.h"
#include <new>
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "freertos/task.h"
#include <cmath>
#include "artwork_transfer.h"
#include "esp_heap_caps.h"

static bool ready;
static httpd_handle_t server;
static httpd_req_t *current_request;
static int active_fd = -1;
static constexpr size_t max_ws_frame = 256 * 1024 + 12;
struct Session { int fd; int64_t last_byte = 0; lyrics_wire::Decoder decoder; };
static std::string active_id;
static std::string active_media, active_mode = "original";
static bool active_bilingual;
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
    auto *lyrics = cJSON_GetObjectItemCaseSensitive(state, "lyrics");
    auto *mode = cJSON_GetObjectItemCaseSensitive(lyrics, "display_mode");
    auto *bilingual = cJSON_GetObjectItemCaseSensitive(lyrics, "bilingual");
    if (mode && (!cJSON_IsString(mode) || (strcmp(mode->valuestring, "original") &&
        strcmp(mode->valuestring, "chinese") && strcmp(mode->valuestring, "both")))) return false;
    if (bilingual && !cJSON_IsBool(bilingual)) return false;
    if (cJSON_IsTrue(bilingual) && (!mode || strcmp(mode->valuestring, "both"))) return false;
    if (cJSON_HasObjectItem(track, "media_id") && !valid_string(track, "media_id", 64)) return false;
    auto *lines = cJSON_GetObjectItemCaseSensitive(lyrics, "lines");
    if (!cJSON_IsArray(lines) || cJSON_GetArraySize(lines) > 2000) return false;
    double previous = -1;
    int word_count = 0;
    const cJSON *line;
    cJSON_ArrayForEach(line, lines) {
        if (!valid_number(line, "time_ms", 0, 86400000) || !valid_string(line, "text", 4096)) return false;
        if (cJSON_HasObjectItem(line, "translation") && !valid_string(line, "translation", 4096)) return false;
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
static void send_reply(cJSON *root) {
    char *json = cJSON_PrintUnformatted(root);
    if (json) {
        auto frame = lyrics_wire::encode(json);
        httpd_ws_frame_t packet = {};
        packet.type = HTTPD_WS_TYPE_BINARY;
        packet.payload = frame.data();
        packet.len = frame.size();
        if (current_request) httpd_ws_send_frame(current_request, &packet);
        cJSON_free(json);
    }
    cJSON_Delete(root);
}
// A block ACK needs no heap walk, SD query or UI state snapshot.
static void block_ack(uint32_t sequence, const char *error) {
    auto *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "v", 1);
    cJSON_AddNumberToObject(root, "seq", sequence);
    cJSON_AddStringToObject(root, "service", "LyricsP4");
    cJSON_AddBoolToObject(root, "ok", !error);
    if (error) cJSON_AddStringToObject(root, "error", error);
    send_reply(root);
}
static void reply(double sequence, bool ok, const char *error = "", bool offer_bulk = false) {
    auto *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "v", 1);
    cJSON_AddNumberToObject(root, "seq", sequence);
    cJSON_AddBoolToObject(root, "ok", ok);
    if (offer_bulk) cJSON_AddStringToObject(root, "bulk", "BLK1");
    cJSON_AddStringToObject(root, "service", "LyricsP4");
    cJSON_AddBoolToObject(root, "fonts_ready", ready);
    cJSON_AddStringToObject(root, "transport", "websocket");
    cJSON_AddStringToObject(root, "language_capability", "bilingual_v1");
    cJSON_AddStringToObject(root, "display_mode", active_mode.c_str());
    cJSON_AddBoolToObject(root, "bilingual", active_bilingual);
    cJSON_AddStringToObject(root, "artwork_capability", "artwork_rgb565_v1");
    cJSON_AddBoolToObject(root, "cover_only", true);
    cJSON_AddStringToObject(root, "artwork_id", artwork_id());
    cJSON_AddNumberToObject(root, "psram_free", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(root, "internal_free", heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(root, "internal_largest", heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddBoolToObject(root, "sd_ready", storage_local_ready());
    cJSON_AddNumberToObject(root, "sd_sectors", storage_sector_count());
    cJSON_AddStringToObject(root, "id", active_id.c_str());
    cJSON_AddStringToObject(root, "error", error);
    send_reply(root);
}
static void receive(const std::string &json) {
    const char *end = nullptr;
    auto *root = cJSON_ParseWithLengthOpts(json.c_str(), json.size() + 1, &end, true);
    if (!root) {
        ESP_LOGW("lyrics_ws", "JSON 解析失败，正文长度=%u", unsigned(json.size()));
        return;
    }
    auto *seq = cJSON_GetObjectItemCaseSensitive(root, "seq");
    auto *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    if (!valid_number(root, "v", 1, 1) || !valid_number(root, "seq", 0, 2147483647) || !cJSON_IsString(type)) {
        cJSON_Delete(root); return;
    }
    double sequence = seq->valuedouble;
    if (!strcmp(type->valuestring, "hello")) reply(sequence, true);
    else if (!strncmp(type->valuestring, "art_", 4)) {
        const char *error = ready ? artwork_receive(type->valuestring, root, active_id) : "fonts_missing";
        if (!error) last_sync = esp_timer_get_time();
        reply(sequence, !error, error ? error : "", !strcmp(type->valuestring, "art_begin"));
    }
    else if (!strcmp(type->valuestring, "timeline") || !strcmp(type->valuestring, "sync")) {
        bool timeline = !strcmp(type->valuestring, "timeline");
        auto *id = cJSON_GetObjectItemCaseSensitive(root, "id");
        auto *state = cJSON_GetObjectItemCaseSensitive(root, "state");
        if (!ready) reply(sequence, false, "fonts_missing");
        else if (!valid_string(root, "id", 64) || !id->valuestring[0] || !valid_state(state, timeline)) reply(sequence, false, "invalid_state");
        else if (!timeline && active_id != id->valuestring) reply(sequence, false, "need_timeline");
        else if (!lvgl_port_lock(1000)) reply(sequence, false, "ui_busy");
        else {
            auto *media = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(state, "track"), "media_id");
            std::string media_id = cJSON_IsString(media) && media->valuestring[0] ? media->valuestring : id->valuestring;
            if (timeline && active_media != media_id) artwork_clear();
            lyrics_ui_apply(state, timeline);
            lvgl_port_unlock();
            if (timeline) {
                active_id = id->valuestring;
                active_media = media_id;
                auto *lyrics = cJSON_GetObjectItemCaseSensitive(state, "lyrics");
                auto *mode = cJSON_GetObjectItemCaseSensitive(lyrics, "display_mode");
                active_mode = cJSON_IsString(mode) ? mode->valuestring : "original";
                active_bilingual = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(lyrics, "bilingual"));
            }
            last_sync = esp_timer_get_time();
            online = true;
            reply(sequence, true);
        }
    } else reply(sequence, false, "unknown_type");
    cJSON_Delete(root);
}
// 所有协议状态都只在 HTTP 服务任务中读写；监视任务仅投递检查工作。
static void check_offline(void *) {
    music_transfer_expire();
    if (online && esp_timer_get_time() - last_sync > 3000000 && lvgl_port_lock(100)) {
        lyrics_ui_disconnect();
        lvgl_port_unlock();
        online = false;
    }
}
static void close_session(void *ptr) {
    auto *session = static_cast<Session *>(ptr);
    if (session->fd == active_fd) {
        active_fd = -1;
        if (online && lvgl_port_lock(100)) {
            lyrics_ui_disconnect();
            lvgl_port_unlock();
        }
        online = false;
    }
    delete session;
}
static esp_err_t websocket(httpd_req_t *req) {
    if (req->method == HTTP_GET) {
        if (httpd_ws_get_fd_info(server, httpd_req_to_sockfd(req)) != HTTPD_WS_CLIENT_WEBSOCKET) {
            httpd_resp_set_status(req, "426 Upgrade Required");
            return httpd_resp_sendstr(req, "WebSocket upgrade required");
        }
        auto *session = new (std::nothrow) Session;
        if (!session) return ESP_ERR_NO_MEM;
        session->fd = httpd_req_to_sockfd(req);
        // 同时仅一个同步客户端，新连接接管后关闭旧连接。
        if (active_fd >= 0 && active_fd != session->fd)
            httpd_sess_trigger_close(server, active_fd);
        active_fd = session->fd;
        req->sess_ctx = session;
        req->free_ctx = close_session;
        return ESP_OK;
    }
    auto *session = static_cast<Session *>(req->sess_ctx);
    if (!session || session->fd != active_fd) return ESP_FAIL;
    httpd_ws_frame_t packet = {};
    esp_err_t ret = httpd_ws_recv_frame(req, &packet, 0);
    if (ret != ESP_OK) return ret;
    if ((packet.type != HTTPD_WS_TYPE_BINARY && packet.type != HTTPD_WS_TYPE_CONTINUE) ||
        packet.len > max_ws_frame) return ESP_ERR_INVALID_SIZE;
    if (!packet.len) return ESP_OK;
    auto *payload = static_cast<uint8_t *>(heap_caps_malloc(packet.len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!payload) return ESP_ERR_NO_MEM;
    packet.payload = payload;
    ret = httpd_ws_recv_frame(req, &packet, packet.len);
    if (ret == ESP_OK) {
        ESP_LOGD("lyrics_ws", "RX fd=%d bytes=%u", session->fd, unsigned(packet.len));
        int64_t now = esp_timer_get_time();
        // 长时间未收到完整数据时清除半帧，避免跨断流拼接。
        if (now - session->last_byte > 2000000) session->decoder.reset();
        session->last_byte = now;
        current_request = req;
        if (bulk_wire::matches(payload, packet.len)) {
            bulk_wire::Block b{};
            if (!bulk_wire::parse(payload, packet.len, b)) ret = ESP_ERR_INVALID_CRC;
            else {
                const char *error = ready ? artwork_block(active_id, b.offset, b.total, b.data, b.size) : "fonts_missing";
                if (!error) last_sync = now;
                block_ack(b.seq, error);
            }
        } else session->decoder.feed(payload, packet.len, receive);
        current_request = nullptr;
    }
    heap_caps_free(payload);
    return ret;
}
static esp_err_t health(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char status[768];
    snprintf(status, sizeof(status),
        "{\"service\":\"LyricsP4\",\"transport\":\"websocket\",\"fonts_ready\":%s,"
        "\"uptime_ms\":%lld,\"reset_reason\":%d,\"psram_free\":%u,\"internal_free\":%u,\"internal_largest\":%u,\"dma_free\":%u,\"pet_stack_free\":%u}",
        ready ? "true" : "false", (long long)(esp_timer_get_time() / 1000), int(esp_reset_reason()),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
        unsigned(pet_playback_stack_free()));
    return httpd_resp_sendstr(req, status);
}
static void watchdog(void *) {
    while (true) {
        httpd_queue_work(server, check_offline, nullptr);
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}
esp_err_t transport_start(bool fonts_ready) {
    ready = fonts_ready;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 16384;
    config.max_open_sockets = 4;
    config.recv_wait_timeout = 2;
    config.send_wait_timeout = 2;
    config.lru_purge_enable = true;
    esp_err_t ret = httpd_start(&server, &config);
    if (ret != ESP_OK) return ret;
    httpd_uri_t ws = {};
    ws.uri = "/ws";
    ws.method = HTTP_GET;
    ws.handler = websocket;
    ws.is_websocket = true;
    ret = httpd_register_uri_handler(server, &ws);
    httpd_uri_t info = {};
    info.uri = "/health";
    info.method = HTTP_GET;
    info.handler = health;
    if (ret == ESP_OK) ret = httpd_register_uri_handler(server, &info);
    if (ret == ESP_OK) ret = music_transfer_register(server);
    if (ret == ESP_OK) ret = pet_service_register(server);
    if (ret == ESP_OK && xTaskCreate(watchdog, "lyrics_ws_watch", 3072, nullptr, 3, nullptr) != pdPASS)
        ret = ESP_ERR_NO_MEM;
    if (ret != ESP_OK) { httpd_stop(server); server = nullptr; return ret; }
    ESP_LOGI("lyrics_ws", "WebSocket 服务已启动，路径 /ws；字体状态=%s", ready ? "就绪" : "缺失");
    return ESP_OK;
}
