// TinyUSB 标准 MSC 描述符，参照 ESP-IDF 5.5.4 tusb_msc 示例。
#include "tusb.h"
#include "esp_mac.h"
#include <stdio.h>
#include <string.h>

static const tusb_desc_device_t device = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200, .bDeviceClass = 0, .bDeviceSubClass = 0, .bDeviceProtocol = 0,
    .bMaxPacketSize0 = 64, .idVendor = 0x303a, .idProduct = 0x4002,
    .bcdDevice = 0x0100, .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3,
    .bNumConfigurations = 1,
};
const uint8_t *tud_descriptor_device_cb(void) { return (const uint8_t *)&device; }
#define TOTAL_LENGTH (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)
static const uint8_t fs_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TOTAL_LENGTH, 0, 500),
    TUD_MSC_DESCRIPTOR(0, 4, 0x01, 0x81, 64),
};
static const uint8_t hs_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TOTAL_LENGTH, 0, 500),
    TUD_MSC_DESCRIPTOR(0, 4, 0x01, 0x81, 512),
};
static const tusb_desc_device_qualifier_t qualifier = {
    .bLength = sizeof(tusb_desc_device_qualifier_t), .bDescriptorType = TUSB_DESC_DEVICE_QUALIFIER,
    .bcdUSB = 0x0200, .bDeviceClass = 0, .bDeviceSubClass = 0, .bDeviceProtocol = 0,
    .bMaxPacketSize0 = 64, .bNumConfigurations = 1, .bReserved = 0,
};
const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return tud_speed_get() == TUSB_SPEED_HIGH ? hs_config : fs_config;
}
const uint8_t *tud_descriptor_device_qualifier_cb(void) { return (const uint8_t *)&qualifier; }
const uint8_t *tud_descriptor_other_speed_configuration_cb(uint8_t index) {
    (void)index;
    static uint8_t other[TOTAL_LENGTH];
    memcpy(other, tud_speed_get() == TUSB_SPEED_HIGH ? fs_config : hs_config, sizeof(other));
    other[1] = TUSB_DESC_OTHER_SPEED_CONFIG;
    return other;
}
const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t language) {
    (void)language;
    static uint16_t output[64];
    static char serial[20];
    const char *strings[] = {NULL, "Espressif", "LyricsP4 SD Card", serial, "SD Card"};
    if (index == 0) { output[0] = (TUSB_DESC_STRING << 8) | 4; output[1] = 0x0409; return output; }
    if (index >= sizeof(strings) / sizeof(strings[0])) return NULL;
    if (!serial[0]) {
        uint8_t mac[6]; esp_efuse_mac_get_default(mac);
        snprintf(serial, sizeof(serial), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
    size_t length = strlen(strings[index]);
    if (length > 63) length = 63;
    for (size_t i = 0; i < length; ++i) output[i + 1] = strings[index][i];
    output[0] = (TUSB_DESC_STRING << 8) | (2 * length + 2);
    return output;
}
