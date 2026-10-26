#pragma once
#include "esp_err.h"

esp_err_t network_host_prepare();
esp_err_t network_load_settings(const char *path);
esp_err_t network_start();
bool network_request_scan();
bool network_request_connect(const char *ssid, const char *password);
