/*
 *   AviTab - Aviator's Virtual Tablet
 *   Copyright (C) 2018-2026 Folke Will and Avitab Contributors
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU Affero General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU Affero General Public License for more details.
 *
 *   You should have received a copy of the GNU Affero General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#pragma once

#include <XPLM/XPLMDisplay.h>
#include <mutex>

struct XPlaneUiSharedData;

class XPlaneBaseWindow {
    // (mostly?) abstract class for XPlane floating windows - monitor (in-game and popped-out) and VR
public:
    XPlaneBaseWindow(XPlaneUiSharedData & data);
    virtual ~XPlaneBaseWindow() = default;

    // basic X-Plane window management
    virtual void create() = 0;
    virtual void destroy() = 0;
    virtual void reposition();
    virtual void onPlaneLoad() { }

    bool isActive();
    void watchdog();

protected:
    void render();
    void updateWindowGeometry();

    virtual void getWindowGeometry(int &left, int &top, int &right, int &bottom) = 0;
    virtual const char *windowType() = 0;
    virtual void onWindowResizing() = 0;

    virtual int &winLeft() = 0;
    virtual int &winTop() = 0;
    void fixAspectRatio();

    int onLeftClick(int x, int y, XPLMMouseStatus status);
    int onMouseWheel(int x, int y, int wheel, int clicks);

private:
    bool boxelToPixel(int bx, int by, int &px, int &py);

protected:
    XPlaneUiSharedData & common;
    XPLMWindowID winHandle;
    int winWidth, winHeight;
    int noDrawWatchdog;

};
