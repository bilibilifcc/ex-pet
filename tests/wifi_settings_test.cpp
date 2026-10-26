#include "wifi_settings.h"
#include <iostream>
#include <stdexcept>
#include <string>

static void check(const char *json, bool expected) {
    auto *root = cJSON_Parse(json);
    LyricsWifiSettings settings;
    bool valid = lyrics_wifi_settings(root, settings);
    cJSON_Delete(root);
    if (valid != expected) throw std::runtime_error("Wi-Fi 配置验证失败");
}

int main() {
    try {
        check("{\"ssid\":\"路由器\",\"password\":\"12345678\"}", true);
        check("{\"ssid\":\"open network\"}", true);
        check("{\"ssid\":\"open\",\"password\":\"\"}", true);
        check("{\"ssid\":\"\"}", false);
        check("{\"ssid\":12}", false);
        check("{\"ssid\":\"a\",\"password\":true}", false);
        check("{\"ssid\":\"a\",\"password\":\"short\"}", false);
        check("[]", false);
        check("null", false);
        check("not-json", false);
        const auto valid_hex = "{\"ssid\":\"test\",\"password\":\"" + std::string(64, 'a') + "\"}";
        check(valid_hex.c_str(), true);
        const auto invalid_hex = "{\"ssid\":\"test\",\"password\":\"" + std::string(64, 'z') + "\"}";
        check(invalid_hex.c_str(), false);
        const auto too_long = "{\"ssid\":\"" + std::string(33, 'a') + "\"}";
        check(too_long.c_str(), false);
        std::cout << "Wi-Fi 配置检查通过\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
