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
        KaraokeProgressGuard guard;
        guard.sample(5000, 0, true, 1);
        expect(guard.display(5200), 5200, "正常补间向前");
        guard.sample(5100, 200, true, 1);
        expect(guard.display(5100), 5200, "滞后同步帧不缩回已填色区域");
        expect(guard.display(5250), 5250, "新时间追上后继续前进");
        guard.sample(5000, 400, false, 1);
        expect(guard.display(5000), 5250, "暂停时的较旧位置不回退");
        guard.sample(5200, 600, true, 2);
        expect(guard.display(5600), 5600, "恢复与倍速继续跟随");

        guard.sample(10000, 1000, true, 1, true);
        expect(guard.display(10200), 10200, "切歌重置进度");
        guard.sample(1000, 1200, true, 1);
        expect(guard.display(1000), 10200, "单帧大幅回退不立即采信");
        guard.sample(10100, 1400, true, 1);
        expect(guard.display(10100), 10200, "恢复正常样本取消误判回拖");
        guard.sample(10300, 1600, true, 1);
        expect(guard.display(10300), 10300, "恢复后自然前进");

        // Backward seek: confirmation is based on wall time, not packet count.
        guard.sample(2000, 1800, true, 1);
        guard.sample(2200, 2000, true, 1);
        guard.sample(2400, 2200, true, 1);
        expect(guard.display(2400), 10300, "回拖确认前不跳动");
        guard.sample(2600, 2400, true, 1);
        expect(guard.display(2600), 2600, "连续600ms确认回拖后允许重唱");
        const auto before_seek = karaoke_highlight_width(words, 2100);
        guard.sample(1100, 3000, false, 1, true);
        expect(karaoke_highlight_width(words, guard.display(1100)), 9, "重置后逐字高亮重新计算");
        expect(before_seek, 54, "测试保留原先高亮");

        guard.sample(10000, 4000, false, 1, true);
        guard.sample(2000, 4200, false, 1);
        guard.sample(2000, 4400, false, 1);
        guard.sample(2000, 4600, false, 1);
        guard.sample(2000, 4800, false, 1);
        expect(guard.display(2000), 2000, "暂停状态下也可回拖");
        guard.sample(100, 5000, true, 1, true);
        expect(guard.display(100), 100, "下一首或明确重置不继承上一首进度");
        expect(guard.display(500, 300), 300, "总时长修正后不越界");

        guard.sample(10000, 6000, true, 1, true);
        guard.sample(5000, 6200, true, 1);
        guard.sample(1000, 6400, true, 1);
        guard.sample(6000, 6600, true, 1);
        guard.sample(2000, 6800, true, 1);
        expect(guard.display(2000), 10000, "互相矛盾的回退数据不能累计确认时间");
        guard.sample(5000, 10000, true, 1);
        expect(guard.display(5000), 10000, "长时间断流后重新开始确认");
        guard.cancel_pending_seek();
        guard.sample(5400, 10400, true, 1);
        guard.sample(5600, 10600, true, 1);
        expect(guard.display(5600), 10000, "断开连接不能继承未完成的确认");

        guard.sample(10000, 0xFFFFFF00u, true, 2, true);
        guard.sample(2000, 0xFFFFFF00u, true, 2);
        guard.sample(2400, 0xFFFFFFC8u, true, 2);
        guard.sample(2800, 0x90u, true, 2);
        guard.sample(3200, 0x158u, true, 2);
        expect(guard.display(3200), 3200, "tick回绕及倍速回拖确认");

        // Reproduce a boundary crossing followed by a slightly late media frame.
        guard.sample(9900, 0, true, 1, true);
        expect(guard.display(10020), 10020, "进入下一行");
        guard.sample(9950, 200, true, 1);
        expect(guard.display(9950), 10020, "已进入下一行不能被旧帧拉回上一行");
        std::cout << "逐字时间轴及防回退检查通过\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
