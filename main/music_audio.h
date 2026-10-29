#pragma once
#include "esp_err.h"
#include <cstddef>
#include <cstdint>
esp_err_t music_audio_prepare();
esp_err_t music_audio_open(uint32_t sample_rate);
esp_err_t music_audio_write(void *pcm, size_t bytes);
void music_audio_mute(bool muted);
void music_audio_volume(int volume);
void music_audio_close();
