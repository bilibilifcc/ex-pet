#pragma once
#include <cstdint>

// 持久化 ID 保持稳定；新增风格在注册表中追加，不改已有 ID。
enum class ClockStyle : uint8_t { Minimal = 0, Digital = 1, Nixie = 2 };
inline bool clock_style_valid(ClockStyle style) {
    return style == ClockStyle::Minimal || style == ClockStyle::Digital || style == ClockStyle::Nixie;
}
