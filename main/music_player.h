#pragma once
#include "music_state.h"
#include "system_power_state.h"
#include "esp_err.h"
esp_err_t music_player_start();
// Retains a stream reference on successful enqueue.
namespace pet_audio { class Stream; }
bool music_player_stream(pet_audio::Stream *stream);
bool music_player_request(MusicCommand command, int value = 0);
bool music_player_snapshot(MusicSnapshot &snapshot);
bool music_player_spectrum(MusicSpectrumSnapshot &snapshot);
void music_player_set_spectrum_visible(bool visible);
uint32_t music_player_stack_free();
bool music_player_request_power(SystemPowerCommand command);
bool music_player_power_snapshot(SystemPowerState &state);
