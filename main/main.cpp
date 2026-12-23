#include "lcd_panel.h"
#include "axs15260_6_2in_lcd.h"
#include "storage.h"
#include "transport.h"
#include "network.h"
#include "lyrics_ui.h"
#include "app_ui.h"
#include "app_manager.h"
#include "display_power.h"
#include "timing_service.h"
#include "battery.h"
#include "board_i2c.h"
#include "clock_service.h"
#include "clock_assets.h"
#include "wallpaper_service.h"
#include "pet_playback.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"

extern "C" void app_main(void) {
    const auto *pd = &lcd_panel_axs15260_6_2in;
    const lcd_touch_pins_t touch = {BOARD_I2C_SDA, BOARD_I2C_SCL, GPIO_NUM_27, GPIO_NUM_26};
    esp_lcd_panel_handle_t panel = nullptr, control = nullptr;
    esp_lcd_panel_io_handle_t io = nullptr;
    ESP_ERROR_CHECK(pd->lcd_init(GPIO_NUM_26, GPIO_NUM_30, &touch, &panel, &control, &io));
    lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    port.task_stack = 16384;
    ESP_ERROR_CHECK(lvgl_port_init(&port));
    lvgl_port_display_cfg_t cfg = {};
    cfg.io_handle = io; cfg.panel_handle = panel; cfg.control_handle = control;
    cfg.buffer_size = pd->buffer_px; cfg.double_buffer = pd->double_buffer;
    cfg.hres = pd->h_res; cfg.vres = pd->v_res;
    cfg.color_format = pd->color_format;
    cfg.flags.buff_dma = pd->buff_dma;
    cfg.flags.buff_spiram = pd->buff_spiram;
    cfg.flags.sw_rotate = pd->sw_rotate;
    lvgl_port_display_dsi_cfg_t dsi = {};
    auto *display = lvgl_port_add_disp_dsi(&cfg, &dsi);
    ESP_ERROR_CHECK(display ? ESP_OK : ESP_FAIL);
    lvgl_port_lock(0);
    lv_display_set_rotation(display, pd->init_rotation);
    lvgl_port_unlock();
    if (pd->touch_attach) pd->touch_attach(display, &touch, pd->h_res, pd->v_res);

    esp_err_t net = network_host_prepare();
    if (net != ESP_OK) ESP_LOGE("lyrics", "C5 Hosted 未就绪：%s", esp_err_to_name(net));
    const bool network_ready = net == ESP_OK;
    const ClockStyle initial_clock = clock_service_load_style();

    size_t regular_size = 0, medium_size = 0;
    void *regular = nullptr, *medium = nullptr;
    const NixieAssets *nixie_assets = nullptr;
    if (storage_mount() == ESP_OK) {
        esp_err_t settings = network_load_settings("/sdcard/wifi.json");
        if (settings != ESP_OK) ESP_LOGW("lyrics", "Wi-Fi 配置缺失或无效：%s", esp_err_to_name(settings));
        regular = storage_load_font("lyrics_regular.ttf", &regular_size);
        medium = storage_load_font("lyrics_medium.ttf", &medium_size);
        nixie_assets = clock_assets_load();
    }
    wallpaper_service_start();
    timing_service_start();
    bool ready = false;
    lvgl_port_lock(0);
    if (regular && medium) ready = lyrics_ui_create(regular, regular_size, medium, medium_size);
    if (!ready) {
        heap_caps_free(regular);
        heap_caps_free(medium);
        auto *label = lv_label_create(lv_screen_active());
        lv_label_set_text(label, "SD card fonts missing\nCopy fonts using a card reader, then restart.");
        lv_obj_center(label);
        ESP_LOGE("lyrics", "字体未就绪，请将 sdcard/fonts 复制到内存卡根目录并重启");
    }
    ClockUiConfig clock = {initial_clock, clock_service_save_style, clock_service_time_ready,
        ready ? regular : nullptr, ready ? regular_size : 0};
    clock.nixie = nixie_assets;
    clock.random_value = esp_random;
    app_ui_create(lv_screen_active(), ready, {network_request_scan, network_request_connect}, clock, storage_local_ready,
        {display_power_snapshot, display_power_configure}, {battery_snapshot, battery_configure}, {pet_playback_request_power, pet_playback_power_snapshot},
        {pet_volume_snapshot, pet_volume_set});
    lvgl_port_unlock();
    esp_err_t display_power = display_power_start(GPIO_NUM_30, app_manager_set_display_active);
    if (display_power != ESP_OK) ESP_LOGW("lyrics", "亮度控制未启动：%s", esp_err_to_name(display_power));
    ESP_LOGI("lyrics", "应用首页启动完成；PSRAM=%u，内部空闲=%u，内部最大块=%u 字节",
        unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
    esp_err_t battery = battery_start();
    if (battery != ESP_OK) ESP_LOGW("lyrics", "电量任务未启动：%s", esp_err_to_name(battery));
    esp_err_t playback = pet_playback_start();
    if (playback != ESP_OK) ESP_LOGE("lyrics", "语音任务启动失败：%s", esp_err_to_name(playback));
    ESP_ERROR_CHECK(transport_start(ready));
    esp_err_t clock_result = clock_service_start(network_ready);
    if (clock_result != ESP_OK) ESP_LOGW("lyrics", "时钟服务未启动：%s", esp_err_to_name(clock_result));
    net = network_start();
    if (net != ESP_OK) ESP_LOGW("lyrics", "网络未启动：%s", esp_err_to_name(net));
}
