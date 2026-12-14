#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace lyrics_wire {
constexpr size_t max_payload = 256 * 1024;
// IEEE CRC-32, shared by LYR1, audio and bulk transfers.
inline uint32_t crc32(const uint8_t *data, size_t size) {
    static constexpr auto table = [] {
        std::array<uint32_t, 256> entries{};
        for (uint32_t i = 0; i < entries.size(); ++i) {
            uint32_t x = i;
            for (int bit = 0; bit < 8; ++bit) x = (x >> 1) ^ (0xedb88320u & (0u - (x & 1u)));
            entries[i] = x;
        }
        return entries;
    }();
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < size; ++i) crc = (crc >> 8) ^ table[(crc ^ data[i]) & 255];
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
        // WebSocket 可一次交付完整大帧，内部仍按小块解码以限制缓存峰值。
        while (size) {
            size_t chunk = std::min(size, size_t(512));
            feed_chunk(data, chunk, callback);
            data += chunk;
            size -= chunk;
        }
    }
private:
    template<typename Callback>
    void feed_chunk(const uint8_t *data, size_t size, Callback callback) {
        if (buffer.size() + size > max_payload + 524) { reset(); return; }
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
