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

#include "XPlaneVrWindow.h"
#include "XPlaneUiDriver.h"
#include "Logger.h"
#include "AviTabBuildSettings.h"
#include <cassert>
#include <cstring>

XPlaneVrWindow::XPlaneVrWindow(XPlaneUiSharedData &data)
:   XPlaneBaseWindow(data),
    winCheckTimer(0),
    deferReposition(false)
{
    logger::info("XPlaneVrWindow::XPlaneVrWindow()");
}

void XPlaneVrWindow::create() {
    //logger::verbose("XPlaneVrWindow::create() wh=%lx", winHandle);
    assert(!winHandle);
    if (winHandle) return;

    // Create an XPlane VR (floating) window
    XPLMCreateWindow_t cwp;
    memset(&cwp, 0, sizeof(cwp));
    cwp.structSize = sizeof(cwp);
    cwp.left = 0;
    cwp.top = 0;
    cwp.right = 0;
    cwp.bottom = 0;
    cwp.visible = true;
    cwp.refcon = reinterpret_cast<void*>(this);
    cwp.layer = xplm_WindowLayerFloatingWindows;
    cwp.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    cwp.drawWindowFunc = [](XPLMWindowID id, void* ref) {
        reinterpret_cast<XPlaneVrWindow*>(ref)->onDraw();
        };
    cwp.handleMouseClickFunc = [](XPLMWindowID id, int x, int y, XPLMMouseStatus status, void* ref) -> int {
        return reinterpret_cast<XPlaneVrWindow*>(ref)->onLeftClick(x, y, status);
        };
    cwp.handleRightClickFunc = nullptr;
    cwp.handleKeyFunc = nullptr;
    cwp.handleCursorFunc = [](XPLMWindowID id, int x, int y, void* ref) -> XPLMCursorStatus {
        return reinterpret_cast<XPlaneVrWindow*>(ref)->getCursor(x, y);
        };
    cwp.handleMouseWheelFunc = [](XPLMWindowID id, int x, int y, int wheel, int clicks, void* ref) -> int {
        return reinterpret_cast<XPlaneVrWindow*>(ref)->onMouseWheel(x, y, wheel, clicks);
        };
    winHandle = XPLMCreateWindowEx(&cwp);
    XPLMSetWindowPositioningMode(winHandle, xplm_WindowVR, -1);
    XPLMSetWindowTitle(winHandle, "Aviator's Tablet " AVITAB_VERSION_STR);
    XPLMSetWindowGeometryVR(winHandle, avitab::UiDriverBase::INITIAL_WIDTH, avitab::UiDriverBase::INITIAL_HEIGHT);
    // limit window resizing between half and double (for each dimension)
    XPLMSetWindowResizingLimits(winHandle,
        avitab::UiDriverBase::INITIAL_WIDTH / 2, avitab::UiDriverBase::INITIAL_HEIGHT / 2,
        avitab::UiDriverBase::INITIAL_WIDTH * 2, avitab::UiDriverBase::INITIAL_HEIGHT * 2);
    XPLMSetWindowIsVisible(winHandle, 1);
}

void XPlaneVrWindow::destroy() {
    //logger::verbose("XPlaneVrWindow::destroy() wh=%lx", winHandle);
    if (!winHandle) return;

    XPLMDestroyWindow(winHandle);
    winHandle = nullptr;
}

void XPlaneVrWindow::reposition() {
    //logger::verbose("XPlaneVrWindow::reposition() wh=%lx", winHandle);
    if (winHandle) {
        destroy();
    }
    XPlaneBaseWindow::reposition();
    create();
}

void XPlaneVrWindow::onPlaneLoad() {
    deferReposition = isActive();
}

void XPlaneVrWindow::onDraw()
{
    assert(winHandle);

    // if we get a draw request then the window must be visible, so cancel the watchdog
    noDrawWatchdog = 0;

    // check the window position and size. don't need to do this every frame, to keep the overheads down
    if (++winCheckTimer > 10) {
        winCheckTimer = 0;
        if (deferReposition) {
            deferReposition = false;
            reposition();
        } else {
            updateWindowGeometry();
        }
    }

    render();
}

void XPlaneVrWindow::getWindowGeometry(int &l, int &t, int &r, int &b) {
    l = b = 0; // pretend the window is always anchored at 0,0
    XPLMGetWindowGeometryVR(winHandle, &r, &t);
}

void XPlaneVrWindow::onWindowResizing() {
    // maintain the aspect ratio (TODO - remove this when proper resizing is supported)
    fixAspectRatio();
    XPLMSetWindowGeometryVR(winHandle, winWidth, winHeight);

    // TODO - if/when we support change of window size then notify here

}
