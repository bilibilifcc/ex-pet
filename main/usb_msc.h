#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t usb_msc_start(void);
// 只在电脑发出安全弹出后允许退出；USB任务停止介质服务并重启恢复本地模式。
esp_err_t usb_msc_request_exit(void);
#ifdef __cplusplus
}
#endif
