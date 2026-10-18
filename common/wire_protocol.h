#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace lyrics_wire {
constexpr size_t max_payload = 256 * 1024;
inline uint32_t crc32(const uint8_t *data, size_t size) {
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
inline uint32_t read32(const uint8_t *data) {
    return uint32_t(data[0]) | uint32_t(data[1]) << 8 | uint32_t(data[2]) << 16 | uint32_t(data[3]) << 24;
}
inline void append32(std::vector<uint8_t> &data, uint32_t value) {
    for (int i = 0; i < 4; ++i) data.push_back(uint8_t(value >> (i * 8)));
}
inline std::vector<uint8_t> encode(const std::string &json) {
    if (json.empty() || json.size() > max_payload) return {};
    std::vector<uint8_t> frame{'L', 'Y', 'R', '1'};
    append32(frame, json.size());
    append32(frame, crc32(reinterpret_cast<const uint8_t *>(json.data()), json.size()));
    frame.insert(frame.end(), json.begin(), json.end());
    return frame;
}
class Decoder {
    std::vector<uint8_t> buffer;
public:
    void reset() { buffer.clear(); }
    template<typename Callback>
    void feed(const uint8_t *data, size_t size, Callback callback) {
        // 接收者每次最多交付 512 字节，异常流不会无限扩张缓冲。
        if (size > 512 || buffer.size() + size > max_payload + 524) { reset(); return; }
        buffer.insert(buffer.end(), data, data + size);
        const uint8_t magic[] = {'L', 'Y', 'R', '1'};
        while (true) {
            auto start = std::search(buffer.begin(), buffer.end(), magic, magic + 4);
            if (start == buffer.end()) {
                if (buffer.size() > 3) buffer.erase(buffer.begin(), buffer.end() - 3);
                return;
            }
            buffer.erase(buffer.begin(), start);
            if (buffer.size() < 12) return;
            uint32_t length = read32(buffer.data() + 4);
            if (!length || length > max_payload) { buffer.erase(buffer.begin()); continue; }
            if (buffer.size() < length + 12) return;
            if (crc32(buffer.data() + 12, length) != read32(buffer.data() + 8)) {
                buffer.erase(buffer.begin()); continue;
            }
            callback(std::string(reinterpret_cast<const char *>(buffer.data() + 12), length));
            buffer.erase(buffer.begin(), buffer.begin() + length + 12);
        }
    }
};
}
