#include "karaoke_timing.h"
#include <iostream>
#include <stdexcept>

static void expect(double actual, double expected, const char *name) {
    if (std::abs(actual - expected) > 0.001) throw std::runtime_error(name);
}

int main() {
    try {
        const std::vector<KaraokeSegment> words = {{1000, 1400, 0, 36}, {1800, 2400, 36, 72}};
        expect(karaoke_highlight_width(words, 999), 0, "开始前不点亮");
        expect(karaoke_highlight_width(words, 1200), 18, "当前字按时长填充");
        expect(karaoke_highlight_width(words, 1600), 36, "字间空拍保持已完成部分");
        expect(karaoke_highlight_width(words, 2100), 54, "第二字半字填充");
        expect(karaoke_highlight_width(words, 3000), 72, "行末全部点亮");
        expect(karaoke_highlight_width(words, 1100), 9, "向后拖动重新计算");
        expect(karaoke_highlight_width({{100, 100, 0, 24}}, 100), 24, "零时长立即点亮");
        expect(karaoke_highlight_width({}, 10000), 0, "无逐字数据");
        expect(karaoke_highlight_width(words, -1000), 0, "负偏移不会提前点亮");
        expect(karaoke_playback_position(5000, 900, false, 1, 10000), 5000, "暂停冻结");
        expect(karaoke_playback_position(5000, 900, true, 1, 10000), 5900, "播放时补间");
        expect(karaoke_playback_position(5000, 900, true, 2, 10000), 6800, "倍速跟随");
        expect(karaoke_playback_position(9900, 900, true, 1, 10000), 10000, "不越过总时长");
        std::cout << "13 项逐字时间轴检查通过\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
