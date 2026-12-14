#pragma once
#include <lvgl.h>
lv_obj_t *pet_ui_create();
void pet_ui_apply(const char *text, unsigned emotion);
void pet_ui_set_images(const lv_image_dsc_t *images, const char *name = "月社妃");
