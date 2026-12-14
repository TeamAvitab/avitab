// This file is part of the Avitab project. See the README and LICENSE for details.
#pragma once

#include <functional>

// Only the UI surface used by XPlaneSimDriver. Both the real driver translation
// unit and the test include this definition; no production UI objects are linked.
class XPlaneUiDriver {
public:
    int watchdogCalls = 0;
    std::function<void()> onWatchdog;

    void watchdog() {
        ++watchdogCalls;
        if (onWatchdog) onWatchdog();
    }
    void toggleTablet() {}
    void resetWindowPosition() {}
    void leftClickFeed(bool) {}
    void mouseWheelFeed(int) {}
    void readPointerState(int &x, int &y, bool &pressed) { x = y = 0; pressed = false; }
};
