#pragma once
#include "system_power_state.h"
#include "audio_volume.h"
bool pet_volume_snapshot(AudioVolume &state);
bool pet_volume_set(int percent);
#include "esp_err.h"
esp_err_t pet_playback_start();
// Retains a stream reference on successful enqueue.
namespace pet_audio { class Stream; }
bool pet_playback_stream(pet_audio::Stream *stream);
// Fully buffered mono 24 kHz alerts share the output with speech.
bool pet_playback_alert(pet_audio::Stream *stream);
bool pet_playback_stop();
uint32_t pet_playback_stack_free();
bool pet_playback_request_power(SystemPowerCommand command);
bool pet_playback_power_snapshot(SystemPowerState &state);
