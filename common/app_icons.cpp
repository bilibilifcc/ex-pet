#include "app_icons.h"
#include "generated/iconpark_masks.h"

lv_obj_t *app_icon_create(lv_obj_t *parent, AppIcon icon, unsigned size, uint32_t color) {
    auto *image = lv_image_create(parent);
    app_icon_set(image, icon, size);
    lv_obj_set_style_image_recolor(image, lv_color_hex(color), 0);
    lv_obj_set_style_image_recolor_opa(image, LV_OPA_COVER, 0);
    lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    return image;
}
void app_icon_set(lv_obj_t *image, AppIcon icon, unsigned size) {
    lv_image_set_src(image, app_icon_source(icon, size));
}
