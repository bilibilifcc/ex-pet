#pragma once
#include "timing.h"
#include <lvgl.h>

struct TimingServices {
    timing::Stats initial{};
    void (*save)(const timing::Stats &) = nullptr;
    void (*ring)(timing::Bell) = nullptr;
    bool (*storage_ok)() = nullptr;
    void (*keep_awake)(bool) = nullptr;
};
void timing_app_configure(const TimingServices &services);
lv_obj_t *timing_app_create();
void timing_app_enter();
void timing_app_leave();
