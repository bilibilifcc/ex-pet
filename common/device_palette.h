#pragma once
#include <cstdint>

// Shared by LVGL and Qt. Values are 24-bit RGB.
namespace device_palette {
constexpr uint32_t background = 0x090909, panel = 0x181818, accent = 0xF2F2F2;
constexpr uint32_t foreground = 0xEAEAEA, muted = 0x909090, border = 0x333333;
constexpr uint32_t control = 0x272727, selected = 0x353535;
} // namespace device_palette
