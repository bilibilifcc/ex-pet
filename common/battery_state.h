#pragma once

struct BatteryState {
    bool available = false;
    bool present = false;
    bool usb_power = false;
    bool charging = false;
    bool charged = false;
    int percent = -1;
    int millivolts = 0;
};
