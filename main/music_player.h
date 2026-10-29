#pragma once
#include "music_state.h"
#include "esp_err.h"
esp_err_t music_player_start();
bool music_player_request(MusicCommand command, int value = 0);
bool music_player_snapshot(MusicSnapshot &snapshot);
uint32_t music_player_stack_free();
