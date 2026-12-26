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

#include "XPlaneAvionicsDevice.h"
#include "XPlaneUiDriver.h"
#include "Logger.h"
#include <nlohmann/json.hpp>
#include <XPLM/XPLMGraphics.h>
#include <XPLM/XPLMPlugin.h>
#include <XPLM/XPLMUtilities.h>
#include "platform/OpenGLdefs.h"

XPlaneAvionicsDevice::XPlaneAvionicsDevice(XPlaneUiSharedData &sd)
:   common(sd)
{
    int xplaneVersion, xplmVersion;
    XPLMHostApplicationID hostId;
    XPLMGetVersions(&xplaneVersion, &xplmVersion, &hostId);
    if (xplmVersion >= 410) {
        xplmCreateAvionics = (CreateAvionicsPtr) XPLMFindSymbol("XPLMCreateAvionicsEx");
        xplmDestroyAvionics = (DestroyAvionicsPtr) XPLMFindSymbol("XPLMDestroyAvionics");
        xplmIsAvionicsBound = (IsAvionicsBoundPtr) XPLMFindSymbol("XPLMIsAvionicsBound");
    }

    devicePoweredRef = std::make_unique<xdata::DataRefExport<int>>("avitab/avionics_device_powered", this,
        [] (void *self) { return (reinterpret_cast<XPlaneAvionicsDevice *>(self))->devicePowered; },
        [] (void *self, int v) { (reinterpret_cast<XPlaneAvionicsDevice *>(self))->devicePowered = v; });

    // NB this is a placeholder for future implementation
    // deviceRotation is an angle in degrees clockwise from vertical. 0 indicates the traditional
    // Avitab landscape format. Avitab will update its screen size and rendering transformations
    // when the rotation changes and remains steady for a short time (eg 2s). Internally the
    // orientation will snap to the nearest of the 4 cardinal axis.
    deviceRotationRef = std::make_unique<xdata::DataRefExport<int>>("avitab/avionics_device_rotation", this,
        [] (void *self) { return (reinterpret_cast<XPlaneAvionicsDevice *>(self))->deviceRotation; },
        [] (void *self, int r) { (reinterpret_cast<XPlaneAvionicsDevice *>(self))->deviceRotation = r; });

    supportedRef = std::make_unique<xdata::DataRefExport<int>>("avitab/avionics_device_supported", this,
        [] (void *self) { return reinterpret_cast<XPlaneAvionicsDevice *>(self)->isAvailable() ? 1 : 0; });

}

XPlaneAvionicsDevice::~XPlaneAvionicsDevice() {
    destroy();
    devicePoweredRef.reset();
    supportedRef.reset();
}

void XPlaneAvionicsDevice::onPlaneLoad(const nlohmann::json &cfg) {

    // if the avionics device is currently active then don't remove it, because X-Plane
    // will continue to use its callbacks. this typically only happens if the Avitab
    // plugin is disabled by another plugin, which is an unusual corner case.
    if (isActive()) {
        logger::info("Avionics device in use: ignoring change in configuration");
        return;
    }

    // a completely empty json config indicates the device is not confgured
    bool real_config = cfg.value("from_avitab_json", false);
    bool disabled = cfg.value("disabled", false);
    if (real_config && !disabled) {
        // extract the mandatory and optional fields from the json config
        deviceId = cfg.value("id", "org.teamavitab.avitab");
        deviceName = cfg.value("name", "AviTab");
        deviceWidth = cfg.value("width", 800);
        deviceHeight = cfg.value("height", 480);
        bool powered = cfg.value("powered", false);
        create(powered);
    } else {
        destroy();
    }
}

bool XPlaneAvionicsDevice::isActive() const {
    auto bound = deviceHandle && xplmIsAvionicsBound && xplmIsAvionicsBound(deviceHandle);
    return bound;
}

void XPlaneAvionicsDevice::create(bool forcePowered) {
    if (!xplmCreateAvionics || !xplmDestroyAvionics) {
        logger::info("Avionics devices not supported: X-Plane 12.4.1 or later is required.");
        return;
    }

    destroy();

    logger::info("Creating avionics device '%s'", deviceId.c_str());

    XPLMCreateAvionics_t params;
    params.structSize = sizeof(params);
    params.screenWidth = deviceWidth;
    params.screenHeight = deviceHeight;
    // X-Plane requires the bezel rect to be at least as large as the screen; a
    // bezel equal to the screen size (offset 0,0) means "no border", not size 0.
    params.bezelWidth = deviceWidth;
    params.bezelHeight = deviceHeight;
    params.screenOffsetX = 0;
    params.screenOffsetY = 0;
    params.drawOnDemand = 0;
    params.bezelDrawCallback = nullptr;
    params.drawCallback = [] (void *ref) {
        reinterpret_cast<XPlaneAvionicsDevice *>(ref)->onDraw();
    };
    params.bezelClickCallback = nullptr;
    params.bezelRightClickCallback = nullptr;
    params.bezelScrollCallback = nullptr;
    params.bezelCursorCallback = nullptr;
    params.screenTouchCallback = [] (int x, int y, XPLMMouseStatus status, void *ref) -> int {
        return reinterpret_cast<XPlaneAvionicsDevice *>(ref)->onClick(x, y, status);
    };
    params.screenRightTouchCallback = [] (int x, int y, XPLMMouseStatus status, void *ref) -> int {
        return 0;
    };
    params.screenScrollCallback = [] (int x, int y, int wheel, int clicks, void *ref) -> int {
        return reinterpret_cast<XPlaneAvionicsDevice *>(ref)->onWheel(x, y, wheel, clicks);
    };
    params.screenCursorCallback = [] (int x, int y, void *ref) -> XPLMCursorStatus {
        return xplm_CursorDefault;
    };
    params.keyboardCallback = nullptr;
    // Tablet display is always-on: ignore the aircraft's rheostat and bus voltage
    // Brightness is determined by the Brightness Slider and ambient factor
    params.brightnessCallback = [] (float rheo, float ambient, float busVoltsRatio, void *ref) -> float {
        float nightMin = 0.15;
        return reinterpret_cast<XPlaneAvionicsDevice *>(ref)->common.brightness * (nightMin + (1.0f - nightMin) * ambient);
    };
    params.deviceID = const_cast<char *>(deviceId.c_str());
    params.deviceName = const_cast<char *>(deviceName.c_str());
    params.refcon = this;

    deviceHandle = xplmCreateAvionics(&params);
    if (!deviceHandle) {
        // don't throw out of an X-Plane callback; carry on in window-only mode
        logger::error("Couldn't create avionics device - window only mode");
        return;
    }

    if (forcePowered) {
        devicePowered = 1;
    }
}

void XPlaneAvionicsDevice::destroy() {
    if (deviceHandle && xplmDestroyAvionics) {
        logger::info("Removing avionics device");
        xplmDestroyAvionics(deviceHandle);
    }
    deviceHandle = nullptr;
}

void XPlaneAvionicsDevice::onDraw() {

    // The device's screen is a persistent framebuffer that X-Plane does not clear between
    // calls, so an explicitly blanked screen is drawn whenever AviTab isn't showing content.
    if (!devicePowered || !common.isPluginEnabled || (common.glTextureId < 0)) {
        XPLMSetGraphicsState(0, 0, 0, 0, 0, 0, 0);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    int left = 0;
    int top = deviceHeight;
    int right = deviceWidth;
    int bottom = 0;
    common.correctRatio(left, top, right, bottom, true);

    XPLMBindTexture2d(common.glTextureId, 0);
    common.redrawTexture();

    XPLMSetGraphicsState(0, 1, 0, 0, 0, 0, 0);
    glColor3f(1, 1, 1);
    common.renderTexture(left, top, right, bottom);
}

bool XPlaneAvionicsDevice::onClick(int x, int y, XPLMMouseStatus status) {
    if (!devicePowered || !common.isPluginEnabled) {
        // A blank screen ignores input, like the cockpit panel. Still release a press
        // that began before it was powered off, so AviTab isn't left with a held button.
        if (status == xplm_MouseUp && common.mousePressed) {
            common.mousePressed = false;
            return true;
        }
        return false;
    }

    switch (status) {
    case xplm_MouseDown:
    case xplm_MouseDrag:
        // the device reports screen coordinates with y=0 at the bottom, but AviTab's own
        // buffer coordinates have y=0 at the top.
        // Set the position before the pressed state, so the GUI thread never sees a
        // press together with a stale position.
        common.mouseX = x;
        common.mouseY = common.frameBufferHeight - 1 - y;
        common.mousePressed = true;
        break;
    case xplm_MouseUp:
        // X-Plane always reports (0,0) for MouseUp on avionics devices, so keep the last
        // Down/Drag position: widgets like the dropdown list use the release position.
        common.mousePressed = false;
        break;
    default:
        return false;
    }

    return true;
}

bool XPlaneAvionicsDevice::onWheel(int x, int y, int wheel, int clicks) {
    if (!devicePowered || !common.isPluginEnabled) {
        return false;
    }

    common.mouseX = x;
    common.mouseY = common.frameBufferHeight - 1 - y;
    common.wheelClicks = clicks;

    return true;
}
