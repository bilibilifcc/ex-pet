#pragma once
#include "cJSON.h"
#include <string>
#include <cstdint>
// 所有调用来自同一传输任务；图像切换在 LVGL 锁内完成。
const char *artwork_receive(const char *type, const cJSON *root, const std::string &track);
const char *artwork_id();
void artwork_clear();
const char *artwork_block(const std::string &track, size_t offset, size_t total, const uint8_t *data, size_t length);
