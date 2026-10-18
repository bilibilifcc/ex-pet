#include "msc_blocks.h"
#include <array>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <cstdlib>

static std::array<uint8_t, 512 * 32> disk;
static bool fail_read, fail_write;
static int read_blocks(void *buffer, unsigned int sector, unsigned int count) {
    if (fail_read || sector + count > 32) return -1;
    memcpy(buffer, disk.data() + sector * 512, count * 512); return 0;
}
static int write_blocks(const void *buffer, unsigned int sector, unsigned int count) {
    if (fail_write || sector + count > 32) return -1;
    memcpy(disk.data() + sector * 512, buffer, count * 512); return 0;
}
static uint8_t scratch[4096];
static int32_t transfer(size_t position, void *buffer, size_t count, bool write) {
    return msc_blocks_transfer(512, 32, position / 512, position % 512, buffer, count, write,
        scratch, sizeof(scratch), read_blocks, write_blocks);
}
static void check(bool condition) { if (!condition) std::exit(1); }
int main() {
    // 覆盖未对齐、跨扇区、跨4KiB批次以及卡尾请求；整张卡对照能发现误改邻接字节。
    for (size_t position : {0u, 1u, 511u, 512u, 513u, 4095u, 16300u}) {
        for (size_t length : {0u, 1u, 17u, 511u, 512u, 513u, 4096u, 7000u}) {
            if (position + length > disk.size()) continue;
            for (size_t i = 0; i < disk.size(); ++i) disk[i] = uint8_t(i * 37);
            auto expected = disk;
            std::vector<uint8_t> data(length, 0xab), result(length);
            std::fill(expected.begin() + position, expected.begin() + position + length, 0xab);
            check(transfer(position, data.data(), length, true) == (int)length);
            check(disk == expected);
            check(transfer(position, result.data(), length, false) == (int)length && result == data);
        }
    }
    uint8_t byte = 0;
    check(transfer(disk.size(), &byte, 1, true) == -1);
    check(msc_blocks_transfer(512, 32, UINT32_MAX, UINT32_MAX, &byte, 1, false,
        scratch, sizeof(scratch), read_blocks, write_blocks) == -1);
    fail_read = true;
    check(transfer(1, &byte, 1, true) == -1);
    fail_read = false; fail_write = true;
    check(transfer(0, &byte, 1, true) == -1);
    std::puts("MSC 部分扇区、边界、跨批次与读写失败检查通过");
}
