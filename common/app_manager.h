#pragma once
#include <lvgl.h>
#include <cstddef>
#include "app_icons.h"

// 描述对象及字符串必须保持到重启；所有调用均须持有 LVGL 锁。
struct AppDefinition {
    const char *id;
    const char *name_cn, *name_en;
    AppIcon icon;
    const char *description_cn, *description_en;
    lv_obj_t *(*create)(); // 首次打开创建；返回常驻的顶层 screen
    void (*enter)() = nullptr;
    void (*leave)() = nullptr;
    bool (*available)() = nullptr;
};

bool app_manager_init(lv_obj_t *home, const AppDefinition *definitions, size_t count);
bool app_manager_open(const char *id);
void app_manager_home();
void app_manager_set_display_active(bool active);
// 子页面可指定返回动作；默认从左或右边缘向内滑动返回首页。false可禁用边缘手势。
bool app_manager_bind_page(const char *id, lv_obj_t *screen, bool edge_back = true,
                           void (*back)() = nullptr);
