#pragma once

struct AudioVolume {
    static constexpr int initial = 45;
    static constexpr bool valid(int value) { return value >= 0 && value <= 100; }
    int percent = initial;
    bool save_failed = false;
    bool output_failed = false;
};

struct AudioVolumeActions {
    bool (*snapshot)(AudioVolume &) = nullptr;
    bool (*set)(int) = nullptr;
};
