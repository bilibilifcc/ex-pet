#include "board_i2c.h"
#include <mutex>

esp_err_t board_i2c_get(i2c_master_bus_handle_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    static std::mutex lock;
    static i2c_master_bus_handle_t bus = nullptr;
    std::lock_guard<std::mutex> guard(lock);
    if (!bus) {
        i2c_master_bus_config_t cfg{};
        cfg.i2c_port = I2C_NUM_0;
        cfg.sda_io_num = BOARD_I2C_SDA;
        cfg.scl_io_num = BOARD_I2C_SCL;
        cfg.clk_source = I2C_CLK_SRC_DEFAULT;
        cfg.glitch_ignore_cnt = 7;
        cfg.flags.enable_internal_pullup = true;
        i2c_master_bus_handle_t created = nullptr;
        const esp_err_t ret = i2c_new_master_bus(&cfg, &created);
        if (ret != ESP_OK) return ret;
        bus = created;
    }
    *out = bus;
    return ESP_OK;
}
