#pragma once
#include "music_state.h"
#include "esp_err.h"
esp_err_t music_player_start();
// Takes heap_caps ownership only on success. Stereo s16le, 24 kHz.
bool music_player_speech(uint8_t *pcm, size_t bytes);
bool music_player_request(MusicCommand command, int value = 0);
bool music_player_snapshot(MusicSnapshot &snapshot);
bool music_player_spectrum(MusicSpectrumSnapshot &snapshot);
void music_player_set_spectrum_visible(bool visible);
uint32_t music_player_stack_free();
