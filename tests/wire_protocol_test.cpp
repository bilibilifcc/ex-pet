#include "bulk_wire.h"
#include "wire_protocol.h"
#include <cstdio>
#include <cstdlib>

static void check(bool condition, const char *name) {
    if (!condition) { std::fprintf(stderr, "失败：%s\n", name); std::exit(1); }
}
int main() {
    using namespace lyrics_wire;
    check(crc32(reinterpret_cast<const uint8_t *>("123456789"), 9) == 0xcbf43926, "标准 CRC32");
    const std::string json = "{\"text\":\"逐字歌词\"}";
    auto frame = encode(json);
    check(read32(frame.data() + 4) == json.size(), "UTF-8 字节长度");
    bulk_wire::Block part{};
    std::vector<uint8_t> block(bulk_wire::header + bulk_wire::chunk, 0xa5);
    bulk_wire::seal(block.data(), block.size(), 7, 12, 12 + bulk_wire::chunk);
    check(bulk_wire::parse(block.data(), block.size(), part) && part.offset == 12 && part.seq == 7, "完整块");
    block[12] ^= 1;
    check(!bulk_wire::parse(block.data(), block.size(), part), "偏移损坏");
    block[12] ^= 1;
    block.back() ^= 1;
    check(!bulk_wire::parse(block.data(), block.size(), part), "正文损坏");
    bulk_wire::seal(block.data(), block.size(), 7, 12, bulk_wire::chunk);
    check(!bulk_wire::parse(block.data(), block.size(), part), "超出文件大小");
    check(!bulk_wire::parse(block.data(), 19, part), "短帧");
    bulk_wire::seal(block.data(), bulk_wire::header, 1, 0, 0);
    check(bulk_wire::parse(block.data(), bulk_wire::header, part), "空文件");
    Decoder decoder;
    int count = 0;
    auto accept = [&](const std::string &value) { check(value == json, "正文一致"); ++count; };
    for (auto byte : frame) decoder.feed(&byte, 1, accept);
    check(count == 1, "逐字节分包");
    auto damaged = frame;
    damaged.back() ^= 1;
    damaged.insert(damaged.end(), frame.begin(), frame.end());
    decoder.feed(damaged.data(), damaged.size(), accept);
    check(count == 2, "损坏帧丢弃并恢复");
    uint8_t garbage[] = {'L','Y','R','1',0xff,0xff,0xff,0xff,0,0,0,0};
    decoder.feed(garbage, sizeof(garbage), accept);
    decoder.feed(frame.data(), frame.size(), accept);
    check(count == 3, "超长帧拒绝并恢复");
    decoder.feed(frame.data(), 15, accept);
    decoder.reset();
    decoder.feed(frame.data(), frame.size(), accept);
    check(count == 4, "超时重置后恢复");
    check(encode(std::string(max_payload + 1, 'x')).empty(), "发送长度上限");
    for (size_t size : {size_t(513), size_t(16517), size_t(160000), max_payload}) {
        const std::string large(size, 'x');
        auto bytes = encode(large);
        Decoder websocket;
        int accepted = 0;
        websocket.feed(bytes.data(), bytes.size(), [&](const std::string &value) {
            check(value == large, "WebSocket 大包内容完整");
            ++accepted;
        });
        check(accepted == 1, "单次输入完整大帧不会被512字节限制丢弃");
        auto twice = bytes;
        twice.insert(twice.end(), bytes.begin(), bytes.end());
        websocket.feed(twice.data(), twice.size(), [&](const std::string &value) {
            check(value == large, "大包粘包正文完整");
            ++accepted;
        });
        check(accepted == 3, "多个大包连续输入仍逐帧交付");
        bytes.back() ^= 1;
        bytes.insert(bytes.end(), frame.begin(), frame.end());
        websocket.feed(bytes.data(), bytes.size(), accept);
    }
    check(count == 8, "损坏大包后恢复下一帧");
    std::puts("协议检查通过");
}
