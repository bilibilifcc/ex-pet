#pragma once
#include <string>

enum class SystemPowerCommand { Restart, Shutdown };
struct SystemPowerState {
    bool pending = false;
    bool shutdown_available = false;
    std::string message;
};
// UI callback only enqueues; the audio worker stops playback before executing it.
struct SystemPowerActions {
    bool (*request)(SystemPowerCommand) = nullptr;
    bool (*snapshot)(SystemPowerState &) = nullptr;
};
