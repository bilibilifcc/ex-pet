#pragma once
#include "timing.h"
#include "wire_protocol.h"
#include <cerrno>
#include <cstddef>
#include <cstdio>

namespace timing {
// A torn write only affects the older slot. The checksum covers the sequence
// number too, so corrupt data cannot supersede the last intact snapshot.
class Store {
    struct Record {
        Stats totals;
        uint32_t sequence;
        uint32_t crc;
        uint32_t checksum() const {
            return lyrics_wire::crc32(reinterpret_cast<const uint8_t *>(this), offsetof(Record, crc));
        }
    };
    static_assert(sizeof(Record) == 32);
    const char *paths[2];
    uint32_t sequence = 0;
    bool ready = false;
public:
    Store(const char *first, const char *second) : paths{first, second} {}

    bool restore(Stats &result) {
        ready = false;
        Record best{};
        for (auto path : paths) {
            FILE *f = fopen(path, "rb");
            if (!f) {
                if (errno == ENOENT) continue;
                return false;
            }
            Record data{};
            const bool valid = fread(&data, sizeof(data), 1, f) == 1 && data.crc == data.checksum();
            const bool failed = ferror(f) != 0;
            fclose(f);
            if (failed) return false;
            if (valid && data.sequence > best.sequence) best = data;
        }
        sequence = best.sequence;
        result = best.totals;
        ready = true;
        return true;
    }

    bool persist(const Stats &stats) {
        if (!ready) return false;
        Record next{stats, sequence + 1, 0};
        next.crc = next.checksum();
        FILE *f = fopen(paths[next.sequence % 2], "wb");
        if (!f) return false;
        const bool wrote = fwrite(&next, sizeof(next), 1, f) == 1;
        if (fclose(f) != 0 || !wrote) return false;
        sequence = next.sequence;
        return true;
    }
};
} // namespace timing
