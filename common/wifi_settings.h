#pragma once
#include <cJSON.h>
#include <cstring>
#include <cctype>

struct LyricsWifiSettings {
    char ssid[33] = {};
    char password[65] = {};
};

// 统一校验 SD 配置、触屏输入与已保存网络；密码不写入日志。
inline bool lyrics_wifi_credentials(const char *ssid, const char *key, LyricsWifiSettings &out) {
    if (!ssid || !key) return false;
    size_t name_size = strlen(ssid);
    size_t key_size = strlen(key);
    if (!name_size || name_size > 32 || key_size > 64 || (key_size && key_size < 8)) return false;
    if (key_size == 64) {
        for (size_t i = 0; i < key_size; ++i) if (!std::isxdigit((unsigned char)key[i])) return false;
    }
    out = {};
    memcpy(out.ssid, ssid, name_size);
    memcpy(out.password, key, key_size);
    return true;
}

inline bool lyrics_wifi_settings(const cJSON *root, LyricsWifiSettings &out) {
    auto *ssid = cJSON_GetObjectItemCaseSensitive(root, "ssid");
    auto *password = cJSON_GetObjectItemCaseSensitive(root, "password");
    if (!cJSON_IsObject(root) || !cJSON_IsString(ssid) ||
        (password && !cJSON_IsString(password))) return false;
    return lyrics_wifi_credentials(ssid->valuestring, password ? password->valuestring : "", out);
}
