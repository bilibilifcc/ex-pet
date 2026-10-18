#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <limits.h>

typedef int (*msc_read_fn)(void *, unsigned int, unsigned int);
typedef int (*msc_write_fn)(const void *, unsigned int, unsigned int);

// 将任意字节范围映射到块设备，部分扇区写入先读后改，避免破坏相邻数据。
static inline int32_t msc_blocks_transfer(uint32_t sector_size, uint32_t sector_count,
    uint32_t lba, uint32_t offset, void *buffer, uint32_t length, bool write,
    uint8_t *scratch, size_t scratch_size, msc_read_fn read_blocks, msc_write_fn write_blocks)
{
    uint64_t position = (uint64_t)lba * sector_size + offset;
    uint64_t capacity = (uint64_t)sector_count * sector_size;
    if (!sector_size || sector_size > scratch_size || length > INT32_MAX ||
        (!buffer && length) || !scratch || !read_blocks || !write_blocks ||
        position > capacity || length > capacity - position) return -1;
    uint8_t *bytes = (uint8_t *)buffer;
    uint32_t remaining = length;
    while (remaining) {
        uint32_t sector = position / sector_size;
        uint32_t skip = position % sector_size;
        uint32_t count = 1;
        uint32_t chunk = sector_size - skip;
        if (!skip && remaining >= sector_size) {
            count = remaining / sector_size;
            if (count > scratch_size / sector_size) count = scratch_size / sector_size;
            chunk = count * sector_size;
        } else if (chunk > remaining) chunk = remaining;
        int result = 0;
        if (!write || skip || chunk != count * sector_size) result = read_blocks(scratch, sector, count);
        if (result != 0) return -1;
        if (write) {
            memcpy(scratch + skip, bytes, chunk);
            if (write_blocks(scratch, sector, count) != 0) return -1;
        } else memcpy(bytes, scratch + skip, chunk);
        position += chunk; bytes += chunk; remaining -= chunk;
    }
    return length;
}
