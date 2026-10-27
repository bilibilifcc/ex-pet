#pragma once
#include <lvgl.h>

// 描述符和 RGB565 像素由启动加载器持有，整个运行期常驻 PSRAM。
struct NixieAssets {
    lv_image_dsc_t digits[10]{};
    lv_image_dsc_t dot{};
};
