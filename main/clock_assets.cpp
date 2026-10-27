#include "clock_assets.h"
#include "wire_protocol.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <cstdio>
#include <cstring>

namespace {
NixieAssets images;
uint8_t *pixels;
constexpr size_t digit_size = 138 * 400 * 2;
constexpr size_t dot_size = digit_size;
constexpr size_t payload_size = 10 * digit_size + dot_size;
uint16_t read16(const uint8_t *data) { return uint16_t(data[0]) | uint16_t(data[1]) << 8; }

void describe(lv_image_dsc_t &image, int width, int height, const uint8_t *data) {
    image.header.magic = LV_IMAGE_HEADER_MAGIC;
    image.header.cf = LV_COLOR_FORMAT_RGB565;
    image.header.w = width;
    image.header.h = height;
    image.header.stride = width * 2;
    image.data_size = width * height * 2;
    image.data = data;
}
}

const NixieAssets *clock_assets_load() {
    if (pixels) return &images;
    FILE *file = fopen("/sdcard/clocks/nixie/nixie.bin", "rb");
    if (!file) {
        ESP_LOGW("clock_assets", "缺少 clocks/nixie/nixie.bin，请复制素材后重启");
        return nullptr;
    }
    uint8_t header[20];
    bool valid = fread(header, 1, sizeof(header), file) == sizeof(header) &&
        !memcmp(header, "NXI2", 4) && read16(header + 4) == 138 && read16(header + 6) == 400 &&
        read16(header + 8) == 10 && read16(header + 10) == 138 && read16(header + 12) == 400 && read16(header + 14) == 0;
    if (valid) pixels = static_cast<uint8_t *>(heap_caps_malloc(payload_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (valid && pixels) valid = fread(pixels, 1, payload_size, file) == payload_size && fgetc(file) == EOF && !ferror(file) &&
        lyrics_wire::crc32(pixels, payload_size) == lyrics_wire::read32(header + 16);
    else valid = false;
    fclose(file);
    if (!valid) {
        heap_caps_free(pixels);
        pixels = nullptr;
        ESP_LOGW("clock_assets", "辉光管素材读取、格式、CRC 或 PSRAM 校验失败");
        return nullptr;
    }
    for (int i = 0; i < 10; ++i) describe(images.digits[i], 138, 400, pixels + i * digit_size);
    describe(images.dot, 138, 400, pixels + 10 * digit_size);
    ESP_LOGI("clock_assets", "辉光管素材已载入 PSRAM：%u 字节", unsigned(payload_size));
    return &images;
}
