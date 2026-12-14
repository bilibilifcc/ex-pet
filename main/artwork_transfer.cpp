#include "artwork_transfer.h"
#include "lyrics_ui.h"
#include "wire_protocol.h"
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "mbedtls/base64.h"
#include <memory>

namespace {
constexpr size_t cover_bytes = 216 * 216 * 2, total_bytes = cover_bytes + 320 * 113 * 2;
struct Asset {
    uint8_t *pixels = nullptr;
    lv_image_dsc_t cover{}, background{};
    std::string id, track;
    size_t received = 0, expected = 0;
    uint32_t crc = 0, accent = 0, dominant = 0;
    ~Asset() { heap_caps_free(pixels); }
};
std::unique_ptr<Asset> current, staging;
const cJSON *item(const cJSON *root, const char *key) { return cJSON_GetObjectItemCaseSensitive(root, key); }
bool integer(const cJSON *root, const char *key, double limit) {
    auto v = item(root, key);
    return cJSON_IsNumber(v) && v->valuedouble >= 0 && v->valuedouble <= limit && v->valuedouble == double(uint64_t(v->valuedouble));
}
void describe(lv_image_dsc_t &image, int w, int h, const uint8_t *data) {
    image.header.magic = LV_IMAGE_HEADER_MAGIC;
    image.header.cf = LV_COLOR_FORMAT_RGB565;
    image.header.w = w; image.header.h = h; image.header.stride = w * 2;
    image.data_size = w * h * 2; image.data = data;
}
}
const char *artwork_id() { return current ? current->id.c_str() : ""; }
void artwork_clear() {
    lyrics_ui_set_artwork(nullptr, nullptr);
    current.reset(); staging.reset();
}
const char *artwork_receive(const char *type, const cJSON *root, const std::string &track) {
    auto track_value = item(root, "track_id");
    if (!cJSON_IsString(track_value) || track != track_value->valuestring || track.empty()) return "art_track_changed";
    if (!strcmp(type, "art_clear")) {
        if (!lvgl_port_lock(1000)) return "ui_busy";
        artwork_clear(); lvgl_port_unlock(); return nullptr;
    }
    if (!strcmp(type, "art_begin")) {
        staging.reset();
        auto id = item(root, "id");
        if (!cJSON_IsString(id) || strlen(id->valuestring) != 64 || !integer(root, "bytes", total_bytes) ||
            (item(root, "bytes")->valueint != total_bytes && item(root, "bytes")->valueint != cover_bytes) || !integer(root, "crc", UINT32_MAX) ||
            !integer(root, "accent", 0xffffff) || !integer(root, "dominant", 0xffffff)) return "invalid_art";
        staging.reset(new Asset());
        staging->expected = item(root, "bytes")->valueint;
        staging->pixels = static_cast<uint8_t *>(heap_caps_malloc(staging->expected, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!staging->pixels) { staging.reset(); return "art_no_memory"; }
        staging->id = id->valuestring; staging->track = track;
        staging->crc = uint32_t(item(root, "crc")->valuedouble);
        staging->accent = uint32_t(item(root, "accent")->valuedouble);
        staging->dominant = uint32_t(item(root, "dominant")->valuedouble);
        return nullptr;
    }
    if (!staging || staging->track != track) return "art_need_begin";
    if (!strcmp(type, "art_chunk")) {
        auto data = item(root, "data");
        if (!integer(root, "offset", total_bytes) || item(root, "offset")->valuedouble != staging->received ||
            !cJSON_IsString(data) || strlen(data->valuestring) > 16384) return "invalid_art_chunk";
        size_t decoded = 0;
        int ret = mbedtls_base64_decode(staging->pixels + staging->received, staging->expected - staging->received,
            &decoded, reinterpret_cast<const unsigned char *>(data->valuestring), strlen(data->valuestring));
        if (ret || !decoded) return "invalid_art_base64";
        staging->received += decoded; return nullptr;
    }
    if (strcmp(type, "art_commit")) return "unknown_type";
    if (staging->received != staging->expected || lyrics_wire::crc32(staging->pixels, staging->expected) != staging->crc) return "art_crc";
    describe(staging->cover, 216, 216, staging->pixels);
    const bool has_background = staging->expected == total_bytes;
    if (has_background) describe(staging->background, 320, 113, staging->pixels + cover_bytes);
    if (!lvgl_port_lock(1000)) return "ui_busy";
    lyrics_ui_set_artwork(&staging->cover, has_background ? &staging->background : nullptr, staging->accent, staging->dominant);
    current = std::move(staging);
    lvgl_port_unlock();
    return nullptr;
}

const char *artwork_block(const std::string &track, size_t offset, size_t total, const uint8_t *data, size_t length) {
    if (!staging || staging->track != track) return "art_need_begin";
    if (total != staging->expected || offset != staging->received || !length || length > total - offset)
        return "invalid_art_chunk";
    memcpy(staging->pixels + offset, data, length);
    staging->received += length;
    return nullptr;
}
