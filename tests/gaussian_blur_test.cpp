#include "gaussian_blur.h"
#include <cstdlib>
#include <cstdio>
static void check(bool value) { if (!value) std::exit(1); }
int main() {
    std::vector<uint8_t> constant(9 * 9 * 4, 75);
    check(gaussian_blur_bgra(constant, 9, 9, 1.5));
    for (size_t i = 0; i < constant.size(); ++i) check(constant[i] == (i % 4 == 3 ? 255 : 75));
    std::vector<uint8_t> impulse(15 * 15 * 4, 0);
    impulse[(7 * 15 + 7) * 4] = 255;
    check(gaussian_blur_bgra(impulse, 15, 15, 1.5));
    auto at = [&](int x, int y) { return impulse[(y * 15 + x) * 4]; };
    check(at(7, 7) > at(6, 7) && at(6, 7) > at(5, 7));
    check(at(6, 7) == at(8, 7) && at(7, 6) == at(7, 8) && at(6, 7) == at(7, 6));
    for (size_t i = 0; i < impulse.size(); ++i) if (i % 4 == 1 || i % 4 == 2) check(impulse[i] == 0);
    check(!gaussian_blur_bgra(impulse, 14, 15, 1));
    check(!gaussian_blur_bgra(impulse, 15, 15, 0));
    check(!gaussian_blur_bgra(impulse, 15, 15, 99));
    std::puts("高斯卷积的常量保持、脉冲扩散、对称性、通道隔离和参数边界检查通过");
}
