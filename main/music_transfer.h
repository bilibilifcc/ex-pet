#pragma once
#include "esp_http_server.h"
esp_err_t music_transfer_register(httpd_handle_t server);
void music_transfer_expire(); // 仅 HTTP 服务任务调用。
