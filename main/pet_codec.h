#pragma once
#include "esp_err.h"
#include <cstddef>
#include <cstdint>
esp_err_t pet_codec_prepare();
esp_err_t pet_codec_open(uint32_t sample_rate);
esp_err_t pet_codec_write(void *pcm, size_t bytes);
void pet_codec_close();
