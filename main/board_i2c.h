#pragma once
#include "driver/i2c_master.h"

#define BOARD_I2C_SDA GPIO_NUM_28
#define BOARD_I2C_SCL GPIO_NUM_29

#ifdef __cplusplus
extern "C" {
#endif
// 触摸和电量计共用，生命周期随整板，设备驱动不得释放。
esp_err_t board_i2c_get(i2c_master_bus_handle_t *out);
#ifdef __cplusplus
}
#endif
