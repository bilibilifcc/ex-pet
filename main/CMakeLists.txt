idf_component_register(
    SRCS
        "main.cpp" "network.cpp" "battery.cpp" "display_power.cpp" "clock_service.cpp" "clock_assets.cpp"
        "pet_service.cpp" "../common/pet_ui.cpp"
        "storage.c" "usb_msc.c" "transport.cpp" "artwork_transfer.cpp"
        "music_player.cpp" "music_audio.cpp" "music_spectrum.cpp" "music_transfer.cpp" "axs15260_6_2in_lcd.c"
        "../common/lyrics_ui.cpp" "../common/clock_ui.cpp" "../common/music_ui.cpp"
        "../common/app_ui.cpp" "../common/app_manager.cpp" "../common/app_icons.cpp"
        "../common/apps/app_registry.cpp" "../common/apps/settings_app.cpp"
    INCLUDE_DIRS "." "../common"
    REQUIRES esp_lcd esp_lcd_axs15260 esp_lvgl_port lvgl json fatfs sdmmc
        esp_driver_sdmmc esp_driver_gpio esp_driver_i2c esp_driver_usb_serial_jtag esp_psram esp_timer
        usb espressif__tinyusb mbedtls esp_http_server esp_hosted esp_wifi esp_wifi_remote nvs_flash esp_netif esp_event esp_hw_support
        esp_driver_i2s esp_driver_ledc esp_audio_codec esp_codec_dev)
target_compile_definitions(${COMPONENT_LIB} PRIVATE LYRICS_ALBUM_COVER=1 LYRICS_BILINGUAL=1)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)

# 与板级驱动使用同一 TinyUSB 版本；本工程只启用 HS MSC。
idf_component_get_property(tusb_lib espressif__tinyusb COMPONENT_LIB)
target_include_directories(${tusb_lib} PUBLIC "${CMAKE_CURRENT_LIST_DIR}/tusb")
target_sources(${tusb_lib} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/tusb/usb_descriptors.c")
