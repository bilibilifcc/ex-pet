#include "bulk_wire.h"
#include "file_access.h"
#include "wallpaper.h"
#include "wallpaper_service.h"
#include <dirent.h>
#include <cerrno>
#include "music_transfer.h"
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
    uint32_t access = 0;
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
// FATFS_FS_LOCK protects open files from rename/unlink.
static_assert(CONFIG_FATFS_FS_LOCK >= 5, "Open SD files require FatFs locking");
bool folder_ok(const std::string &folder) {
    return folder == "musics" || folder == "fonts" || folder == "pet" || folder == "wallpapers" || folder == "clocks/nixie";
}
bool allowed(const std::string &folder, const std::string &name) {
    if (folder == "musics") return name_valid(name);
    if (name.empty() || name.size() > 200 || name[0] == '.' || name.back() == '.' || name.back() == ' ') return false;
    for (unsigned char c : name) if (c < 32 || strchr("/\\:*?\"<>|", c)) return false;
    if (folder == "wallpapers")
        return name.size() > 4 && !strcasecmp(name.c_str() + name.size() - 4, ".bmp");
    return folder_ok(folder);
}
struct CardLease {
    bool held = storage_acquire();
    ~CardLease() { if (held) storage_release(); }
};
const char *manage(const cJSON *root, cJSON *out, const std::string &folder, std::vector<uint8_t> &block) {
    CardLease lease;
    if (!lease.held) return "sd_unavailable";
    std::string dir = "/sdcard/" + folder, type = string(root, "type");
    if (type == "file_list") {
        size_t skip;
        if (!number(root, "start", skip, 100000)) return "invalid_page";
        auto *files = cJSON_AddArrayToObject(out, "files");
        DIR *d = opendir(dir.c_str());
        if (!d) return errno == ENOENT ? nullptr : "sd_read_failed";
        unsigned count = 0;
        while (auto *entry = readdir(d)) {
            std::string name(entry->d_name);
            if (!allowed(folder, name) || entry->d_type == DT_DIR) continue;
            if (skip) { --skip; continue; }
            if (count == 32) { cJSON_AddTrueToObject(out, "more"); break; }
            cJSON_AddItemToArray(files, cJSON_CreateString(name.c_str()));
            ++count;
        }
        closedir(d);
        return nullptr;
    }
    std::string name = string(root, "name");
    if (!allowed(folder, name)) return "invalid_file";
    const auto path = dir + "/" + name;
    struct stat st;
    if (stat(path.c_str(), &st) || !S_ISREG(st.st_mode)) return "missing_file";
    if (type == "file_read") {
        size_t offset;
        if (st.st_size < 0 || st.st_size > 512 * 1024 * 1024 ||
            !number(root, "offset", offset, st.st_size)) return "invalid_offset";
        FILE *f = fopen(path.c_str(), "rb");
        if (!f) return "file_busy";
        if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "binary"))) {
            const size_t n = std::min<size_t>(bulk_wire::chunk, st.st_size - offset);
            block.resize(bulk_wire::header + n);
            const bool ok = !fseek(f, offset, SEEK_SET) && fread(block.data() + bulk_wire::header, 1, n, f) == n;
            fclose(f);
            if (!ok) return "sd_read_failed";
            bulk_wire::seal(block.data(), block.size(), cJSON_GetObjectItemCaseSensitive(root, "seq")->valueint,
                            offset, st.st_size);
            return nullptr;
        }
        size_t n = std::min<size_t>(12288, st.st_size - offset);
        std::vector<unsigned char> raw(n + 1), b64((n+2)/3*4+1);
        bool ok = !fseek(f, offset, SEEK_SET) && fread(raw.data(), 1, n, f) == n;
        fclose(f);
        size_t len;
        if (!ok || mbedtls_base64_encode(b64.data(), b64.size(), &len, raw.data(), n)) return "sd_read_failed";
        cJSON_AddStringToObject(out, "data", reinterpret_cast<char *>(b64.data()));
        cJSON_AddNumberToObject(out, "size", st.st_size);
        return nullptr;
    }
    if (type == "file_rename") {
        std::string target = string(root, "target");
        if (!allowed(folder, target)) return "invalid_file";
        auto dest = dir + "/" + target;
        if (!stat(dest.c_str(), &st)) return "file_exists";
        if (rename(path.c_str(), dest.c_str())) return "file_busy";
    } else if (type == "file_remove") {
        if (unlink(path.c_str())) return "file_busy";
    } else return "unknown_type";
    if (folder == "wallpapers") wallpaper_files_changed();
    return nullptr;
}
const char *append_chunk(Session &s, const uint8_t *data, size_t length) {
    if (!s.file || !length || length > s.size - s.written) return "invalid_chunk";
    s.touched = esp_timer_get_time();
    if (fwrite(data, 1, length, s.file) != length || mbedtls_sha256_update(&s.sha, data, length)) {
        s.abort();
        return "sd_write_failed";
    }
    s.written += length;
    return nullptr;
}
const char *receive(Session &s, const cJSON *root, cJSON *out, std::vector<uint8_t> &block) {
    const char *type = string(root, "type");
    if (!strcmp(type, "hello")) return nullptr;
    if (!strcmp(type, "music_abort")) { s.abort(); return nullptr; }
    if (!strcmp(type, "file_auth")) {
        size_t pin;
        if (!number(root, "pin", pin, 999999) || !file_access::accept(pin)) return "access_denied";
        s.access = pin;
        return nullptr;
    }
    if (!s.access || s.access != file_access::code()) { s.abort(); return "access_denied"; }
    const std::string folder = string(root, "folder");
    if (strncmp(type, "file_", 5) == 0)
        return folder_ok(folder) ? manage(root, out, folder, block) : "invalid_folder";
    if (!strcmp(type, "music_begin")) {
        if (s.file) return "upload_active";
        std::string name = string(root, "name"), hash = string(root, "sha256"); size_t size;
        if (!allowed(folder, name) || !number(root, "size", size, 512 * 1024 * 1024) || !size || hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string::npos) return "invalid_file";
        if (folder == "wallpapers" && size != wallpaper::bmp_size) return "invalid_file";
        auto ext = name.substr(name.find_last_of('.') + 1);
        if (folder == "musics" && (ext == "lrc" || ext == "json") && size > 512 * 1024) return "lyrics_too_large";
        s.lease = storage_acquire(); if (!s.lease) return "sd_unavailable";
        const std::string dir = "/sdcard/" + folder;
        if (folder == "clocks/nixie") mkdir("/sdcard/clocks", 0775);
        mkdir(dir.c_str(), 0775);
        s.destination = dir + "/" + name;
        struct stat info;
        if (stat(s.destination.c_str(), &info) == 0) { s.abort(); return "file_exists"; }
        // 同名上传互斥，目标在 SHA 校验前不会出现在文件列表。
        for (auto *other : sessions) if (other != &s && other->lease && !strcasecmp(other->destination.c_str(), s.destination.c_str())) { s.abort(); return "file_busy"; }
        s.temporary = dir + "/.upload-" + std::to_string(s.fd) + ".part";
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
        return append_chunk(s, decoded.data(), bytes);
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
        if (s.destination.rfind("/sdcard/wallpapers/", 0) == 0) wallpaper_files_changed();
        s.temporary.clear(); s.abort();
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
    auto respond = [&](size_t seq, const char *error, cJSON *reply) {
        cJSON_AddNumberToObject(reply, "v", 1); cJSON_AddNumberToObject(reply, "seq", seq);
        cJSON_AddStringToObject(reply, "service", "LyricsP4"); cJSON_AddBoolToObject(reply, "ok", !error);
        cJSON_AddStringToObject(reply, "error", error ? error : ""); cJSON_AddStringToObject(reply, "music_capability", "sd_files_v2");
        cJSON_AddNumberToObject(reply, "offset", s->written);
        auto *encoded = cJSON_PrintUnformatted(reply);
        if (encoded) {
            auto frame = lyrics_wire::encode(encoded); httpd_ws_frame_t response = {};
            response.type = HTTPD_WS_TYPE_BINARY; response.payload = frame.data(); response.len = frame.size();
            ret = httpd_ws_send_frame(req, &response);
            cJSON_free(encoded);
        } else ret = ESP_ERR_NO_MEM;
        if (ret != ESP_OK) s->abort();
        cJSON_Delete(reply);
    };
    if (bulk_wire::matches(payload.data(), payload.size())) {
        bulk_wire::Block b{};
        if (!bulk_wire::parse(payload.data(), payload.size(), b)) {
            s->abort();
            return ESP_ERR_INVALID_CRC;
        }
        const char *error = nullptr;
        if (!s->access || s->access != file_access::code()) error = "access_denied";
        else if (!s->file || b.total != s->size || b.offset != s->written) error = "invalid_chunk";
        else error = append_chunk(*s, b.data, b.size);
        if (error) s->abort();
        respond(b.seq, error, cJSON_CreateObject());
        return ret;
    }
    s->decoder.feed(payload.data(), payload.size(), [&](const std::string &json) {
        auto *root = cJSON_ParseWithLengthOpts(json.c_str(), json.size() + 1, nullptr, true);
        size_t seq, version;
        if (!root || !number(root, "v", version, 1) || version != 1 || !number(root, "seq", seq, 2147483647)) {
            cJSON_Delete(root); return;
        }
        auto *reply = cJSON_CreateObject();
        std::vector<uint8_t> block;
        const char *error = receive(*s, root, reply, block);
        if (!error && !block.empty()) {
            httpd_ws_frame_t response = {};
            response.type = HTTPD_WS_TYPE_BINARY;
            response.payload = block.data();
            response.len = block.size();
            if (httpd_ws_send_frame(req, &response) != ESP_OK) ret = ESP_FAIL;
            cJSON_Delete(reply);
        } else {
            if (!strcmp(string(root, "type"), "file_auth")) cJSON_AddStringToObject(reply, "bulk", "BLK1");
            respond(seq, error, reply);
        }
        cJSON_Delete(root);
    });
    return ret;
}
}
void music_transfer_expire() {
    for (auto *s : sessions) if (s->lease && esp_timer_get_time() - s->touched > 30000000) s->abort();
}
esp_err_t music_transfer_register(httpd_handle_t server) {
    httpd_uri_t uri = {}; uri.uri = "/music"; uri.method = HTTP_GET; uri.handler = handler; uri.is_websocket = true;
    return httpd_register_uri_handler(server, &uri);
}
