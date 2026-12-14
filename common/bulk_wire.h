#pragma once
#include "wire_protocol.h"

// One BLK1 block per binary WebSocket message. The endpoint determines its
// purpose. CRC covers sequence, byte offset, total size and unencoded bytes.
namespace bulk_wire {
constexpr size_t header = 20;
constexpr int chunk = 32768;
constexpr int window = 4;
struct Block {
    uint32_t seq, offset, total;
    const uint8_t *data;
    size_t size;
};
inline bool matches(const uint8_t *p, size_t n) {
    return n >= 4 && !std::memcmp(p, "BLK1", 4);
}
inline void put32(uint8_t *p, uint32_t value) {
    for (int i = 0; i < 4; ++i) p[i] = uint8_t(value >> (8 * i));
}
inline void seal(uint8_t *p, size_t n, uint32_t seq, uint32_t offset, uint32_t total) {
    std::memcpy(p, "BLK1", 4);
    put32(p + 8, seq);
    put32(p + 12, offset);
    put32(p + 16, total);
    put32(p + 4, lyrics_wire::crc32(p + 8, n - 8));
}
inline bool parse(const uint8_t *p, size_t n, Block &b) {
    using namespace lyrics_wire;
    if (n < header || n > header + chunk || !matches(p, n) ||
        read32(p + 4) != crc32(p + 8, n - 8)) return false;
    b = {read32(p + 8), read32(p + 12), read32(p + 16), p + header, n - header};
    return b.seq && b.seq <= 0x7fffffff && b.offset <= b.total &&
           b.size <= b.total - b.offset && (b.size || b.offset == b.total);
}
}
