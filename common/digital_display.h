#pragma once
#include <lvgl.h>

// Four seven-segment digits shared by the wall clock and TIMING.
class DigitalDisplay {
    lv_obj_t *segments[4][7]{}, *dots[2]{};
    uint8_t previous[4]{};
    uint32_t lit = 0;
    const uint32_t unlit;
public:
    static constexpr uint32_t mint = 0x72FFB0;
    explicit DigitalDisplay(uint32_t off_color = 0x101513) : unlit(off_color) {}
    void build(lv_obj_t *parent, int top, int height = 238) {
        constexpr int x[] = {0, 168, 392, 560};
        constexpr int parts[][4] = {{17,0,106,14},{126,17,14,94},{126,127,14,94},
            {17,224,106,14},{0,127,14,94},{0,17,14,94},{17,112,106,14}};
        auto bar = [&](int left, int y, int w, int h) {
            auto *obj = lv_obj_create(parent);
            lv_obj_remove_style_all(obj);
            lv_obj_remove_flag(obj, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
            lv_obj_set_pos(obj, 640 + (left - 350) * height / 238, top + y * height / 238);
            lv_obj_set_size(obj, w * height / 238, h * height / 238);
            lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(obj, 4, 0);
            return obj;
        };
        for (int d = 0; d < 4; ++d)
            for (int i = 0; i < 7; ++i)
                segments[d][i] = bar(x[d] + parts[i][0], parts[i][1], parts[i][2], parts[i][3]);
        dots[0] = bar(343, 66, 14, 14);
        dots[1] = bar(343, 156, 14, 14);
        lit = 0;
    }

    void set_colon_visible(bool visible) {
        for (auto *dot : dots) lv_obj_set_flag(dot, LV_OBJ_FLAG_HIDDEN, !visible);
    }

    void show(int left, int right, uint32_t color, bool ready = true) {
        static constexpr uint8_t masks[] = {0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F};
        const int values[] = {left / 10, left % 10, right / 10, right % 10};
        if (lit != color)
            for (auto *dot : dots) lv_obj_set_style_bg_color(dot, lv_color_hex(color), 0);
        for (int d = 0; d < 4; ++d) {
            const uint8_t mask = ready ? masks[values[d]] : 0x40;
            if (previous[d] == mask && lit == color) continue;
            for (int i = 0; i < 7; ++i)
                lv_obj_set_style_bg_color(segments[d][i], lv_color_hex(mask & (1 << i) ? color : unlit), 0);
            previous[d] = mask;
        }
        lit = color;
    }
};
