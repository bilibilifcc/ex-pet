#include "music_transfer.h"
#include "music_player.h"
#include "storage.h"
#include "wire_protocol.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include <cJSON.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

namespace {
struct Session {
    int fd = -1;
    lyrics_wire::Decoder decoder;
    FILE *file = nullptr;
    bool lease = false;
    std::string temporary, destination, expected_hash;
    size_t size = 0, written = 0;
    int64_t touched = 0;
    mbedtls_sha256_context sha;
    Session() { mbedtls_sha256_init(&sha); }
    ~Session() { abort(); mbedtls_sha256_free(&sha); }
    void abort() {
        if (file) fclose(file);
        file = nullptr;
        if (lease) {
            if (!temporary.empty()) unlink(temporary.c_str());
            storage_release();
        }
        lease = false; temporary.clear(); destination.clear(); written = size = 0;
    }
};
std::vector<Session *> sessions;
bool name_valid(const std::string &name) {
    if (name.empty() || name.size() > 200 || name[0] == '.' || name.back() == ' ' || name.back() == '.') return false;
    for (unsigned char c : name) if (c < 32 || strchr("/\\:*?\"<>|", c)) return false;
    auto dot = name.find_last_of('.'); if (dot == std::string::npos || !dot) return false;
    auto ext = name.substr(dot);
    return !strcasecmp(ext.c_str(), ".mp3") || !strcasecmp(ext.c_str(), ".wav") || ext == ".lrc" || ext == ".json";
}
const char *string(const cJSON *obj, const char *key) {
    auto *v = cJSON_GetObjectItemCaseSensitive(obj, key); return cJSON_IsString(v) ? v->valuestring : "";
}
bool number(const cJSON *obj, const char *key, size_t &value, size_t maximum) {
    auto *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(v) || !std::isfinite(v->valuedouble) || v->valuedouble < 0 || v->valuedouble > maximum || floor(v->valuedouble) != v->valuedouble) return false;
    value = v->valuedouble; return true;
}
const char *receive(Session &s, const cJSON *root) {
    const char *type = string(root, "type");
    if (!strcmp(type, "hello")) return nullptr;
    if (!strcmp(type, "music_abort")) { s.abort(); return nullptr; }
    if (!strcmp(type, "music_begin")) {
        if (s.file) return "upload_active";
        std::string name = string(root, "name"), hash = string(root, "sha256"); size_t size;
        if (!name_valid(name) || !number(root, "size", size, 512 * 1024 * 1024) || !size || hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string::npos) return "invalid_file";
        auto ext = name.substr(name.find_last_of('.'));
        if ((ext == ".lrc" || ext == ".json") && size > 512 * 1024) return "lyrics_too_large";
        s.lease = storage_acquire(); if (!s.lease) return "sd_unavailable_or_usb_mode";
        mkdir("/sdcard/musics", 0775);
        s.destination = "/sdcard/musics/" + name;
        struct stat info;
        if (stat(s.destination.c_str(), &info) == 0) { s.abort(); return "file_exists"; }
        // 同名上传互斥，目标在 SHA 校验前永远不会进入歌曲列表。
        for (auto *other : sessions) if (other != &s && other->lease && other->destination == s.destination) { s.abort(); return "file_busy"; }
        s.temporary = "/sdcard/musics/.upload-" + std::to_string(s.fd) + ".part";
        s.file = fopen(s.temporary.c_str(), "wb");
        if (!s.file) { s.abort(); return "sd_write_failed"; }
        s.size = size; s.written = 0; s.expected_hash = hash; s.touched = esp_timer_get_time();
        if (mbedtls_sha256_starts(&s.sha, 0)) { s.abort(); return "hash_init_failed"; }
        return nullptr;
    }
    if (!s.file) return "no_upload";
    s.touched = esp_timer_get_time();
    if (!strcmp(type, "music_chunk")) {
        size_t offset; const char *data = string(root, "data"); size_t length = strlen(data);
        if (!number(root, "offset", offset, s.size) || offset != s.written || !length || length > 32768) return "invalid_chunk";
        std::vector<uint8_t> decoded(length * 3 / 4 + 3); size_t bytes = 0;
        if (mbedtls_base64_decode(decoded.data(), decoded.size(), &bytes, reinterpret_cast<const uint8_t *>(data), length) || !bytes || bytes > s.size - s.written) return "invalid_base64_or_size";
        if (fwrite(decoded.data(), 1, bytes, s.file) != bytes || mbedtls_sha256_update(&s.sha, decoded.data(), bytes)) { s.abort(); return "sd_write_failed"; }
        s.written += bytes; return nullptr;
    }
    if (!strcmp(type, "music_commit")) {
        if (s.written != s.size) return "incomplete_file";
        uint8_t digest[32]; char hex[65];
        if (mbedtls_sha256_finish(&s.sha, digest)) { s.abort(); return "hash_failed"; }
        for (int i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
        if (s.expected_hash != hex) { s.abort(); return "sha256_mismatch"; }
        bool flushed = fflush(s.file) == 0 && fsync(fileno(s.file)) == 0;
        if (fclose(s.file)) flushed = false;
        s.file = nullptr;
        struct stat info;
        if (!flushed || stat(s.destination.c_str(), &info) == 0 || rename(s.temporary.c_str(), s.destination.c_str())) { s.abort(); return "commit_failed"; }
        s.temporary.clear(); s.abort();
        music_player_request(MusicCommand::Scan);
        return nullptr;
    }
    return "unknown_type";
}
void close(void *ptr) {
    auto *s = static_cast<Session *>(ptr);
    sessions.erase(std::remove(sessions.begin(), sessions.end(), s), sessions.end());
    delete s;
}
esp_err_t handler(httpd_req_t *req) {
    if (req->method == HTTP_GET) {
        auto *s = new (std::nothrow) Session;
        if (!s) return ESP_ERR_NO_MEM;
        s->fd = httpd_req_to_sockfd(req); req->sess_ctx = s; req->free_ctx = close;
        sessions.push_back(s); return ESP_OK;
    }
    auto *s = static_cast<Session *>(req->sess_ctx); if (!s) return ESP_FAIL;
    httpd_ws_frame_t packet = {};
    auto ret = httpd_ws_recv_frame(req, &packet, 0);
    if (ret != ESP_OK) return ret;
    if (packet.type != HTTPD_WS_TYPE_BINARY || packet.len > 48 * 1024 || !packet.len) return ESP_ERR_INVALID_SIZE;
    std::vector<uint8_t> payload(packet.len); packet.payload = payload.data();
    ret = httpd_ws_recv_frame(req, &packet, packet.len);
    if (ret != ESP_OK) return ret;
    // 独立 /music 连接不抢占实时歌词 /ws 客户端，仍沿用 LYR1 CRC 与序号 ACK。
    s->decoder.feed(payload.data(), payload.size(), [&](const std::string &json) {
        auto *root = cJSON_ParseWithLengthOpts(json.c_str(), json.size() + 1, nullptr, true);
        size_t seq, version;
        if (!root || !number(root, "v", version, 1) || version != 1 || !number(root, "seq", seq, 2147483647)) { cJSON_Delete(root); return; }
        const char *error = receive(*s, root);
        auto *reply = cJSON_CreateObject(); cJSON_AddNumberToObject(reply, "v", 1); cJSON_AddNumberToObject(reply, "seq", seq);
        cJSON_AddStringToObject(reply, "service", "LyricsP4"); cJSON_AddBoolToObject(reply, "ok", !error);
        cJSON_AddStringToObject(reply, "error", error ? error : ""); cJSON_AddStringToObject(reply, "music_capability", "sd_music_v1");
        cJSON_AddNumberToObject(reply, "offset", s->written);
        auto *encoded = cJSON_PrintUnformatted(reply);
        if (encoded) {
            auto frame = lyrics_wire::encode(encoded); httpd_ws_frame_t response = {};
            response.type = HTTPD_WS_TYPE_BINARY; response.payload = frame.data(); response.len = frame.size();
            if (httpd_ws_send_frame(req, &response) != ESP_OK) s->abort();
            cJSON_free(encoded);
        }
        cJSON_Delete(reply); cJSON_Delete(root);
    });
    return ESP_OK;
}
}
void music_transfer_expire() {
    for (auto *s : sessions) if (s->lease && esp_timer_get_time() - s->touched > 30000000) s->abort();
}
esp_err_t music_transfer_register(httpd_handle_t server) {
    httpd_uri_t uri = {}; uri.uri = "/music"; uri.method = HTTP_GET; uri.handler = handler; uri.is_websocket = true;
    return httpd_register_uri_handler(server, &uri);
}
