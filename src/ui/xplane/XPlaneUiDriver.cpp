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

#include "XPlaneUiDriver.h"
#include "Settings.h"
#include "Logger.h"
#include <XPLM/XPLMGraphics.h>
#include "platform/OpenGLdefs.h"
#include <fstream>


XPlaneUiDriver::XPlaneUiDriver()
:   appCloseRequested(false)
{
    xdata::DataRefImport<bool> initialVrState("sim/graphics/VR/enabled", false);
    isVrEnabled = initialVrState;
}

XPlaneUiDriver::~XPlaneUiDriver() {
}

void XPlaneUiDriver::start(std::shared_ptr<avitab::Settings> s, std::shared_ptr<avitab::AviTabCore> core, std::shared_ptr<XPlaneSimDriver> sim) {
    settings = s;

    sharedData.brightnessRef = std::make_unique<xdata::DataRefExport<float>>("avitab/brightness", this,
        [] (void *self) { return (reinterpret_cast<XPlaneUiDriver *>(self))->sharedData.brightness; },
        [] (void *self, float v) { (reinterpret_cast<XPlaneUiDriver *>(self))->sharedData.brightness = (v < 0.1f ? 0.1f : (v > 1.0f ? 1.0f : v)); });

    sharedData.panelPoweredRef = std::make_unique<xdata::DataRefExport<int>>("avitab/panel_powered", this,
        [] (void *self) { return (reinterpret_cast<XPlaneUiDriver *>(self))->sharedData.panelPowered; },
        [] (void *self, int v) { (reinterpret_cast<XPlaneUiDriver *>(self))->sharedData.panelPowered = v; });

    sharedData.panelEnabledRef = std::make_unique<xdata::DataRefExport<int>>("avitab/panel_enabled", this,
        [] (void *self) { return (reinterpret_cast<XPlaneUiDriver *>(self))->sharedData.panelEnabled; },
        [] (void *self, int v) { (reinterpret_cast<XPlaneUiDriver *>(self))->sharedData.panelEnabled = v; });

    sharedData.frameBufferData = data();
    sharedData.frameBufferWidth = width();
    sharedData.frameBufferHeight = height();

    // create the floating window and cockpit panel owning objects
    monitorWindow = std::make_unique<XPlaneMonitorWindow>(sharedData);
    vrWindow = std::make_unique<XPlaneVrWindow>(sharedData);
    avionicsDevice = std::make_unique<XPlaneAvionicsDevice>(sharedData);
    cockpitPanel = std::make_unique<XPlaneCockpitPanel>(sharedData);
    currentWindow = isVrEnabled ? static_cast<XPlaneBaseWindow *>(vrWindow.get()) : static_cast<XPlaneBaseWindow *>(monitorWindow.get());
}

void XPlaneUiDriver::enable(const std::filesystem::path & aircraftDir) {
    logger::info("XPlaneUiDriver::enable()");
    sharedData.isPluginEnabled = true;

    auto cfg = settings->get("/xplane/window");
    bool showWindow = false;
    try {
        monitorWindow->extract_config(cfg);
        showWindow = cfg.value("active", false);
    }
    catch (...) {}

    onPlaneLoad(aircraftDir);

    // Initialise the GL texture that we'll render the Avitab screen into so X-Plane can paint it
    XPLMGenerateTextureNumbers(&sharedData.glTextureId, 1);
    XPLMBindTexture2d(sharedData.glTextureId, 0);
    glTexImage2D(GL_TEXTURE_2D, 0,
            GL_RGBA, this->width(), this->height(), 0,
            GL_BGRA, GL_UNSIGNED_BYTE, data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    // We can't really use the window manager handleKeyFunc, since our windows
    // don't use the X-Plane UI widgets for text entry. So we use a key sniffer
    // which only consumes key events when the GUI can use them.
    XPLMRegisterKeySniffer(onKeySniff, 0, this);

    if (showWindow) {
        toggleTablet();
    }
}

void XPlaneUiDriver::disable() {
    logger::info("XPlaneUiDriver::disable()");
    sharedData.isPluginEnabled = false;

    XPLMUnregisterKeySniffer(onKeySniff, 0, this);

    // save the window state for next time
    nlohmann::json cfg;
    cfg["active"] = currentWindow->isActive();
    monitorWindow->update_config(cfg);
    settings->put("/xplane/window", cfg);

    // hide and destroy the floating window
    appCloseRequested = false;
    currentWindow->destroy();
    // disable the cockpit panel
    onPlaneLoad("");

    GLuint gluId = sharedData.glTextureId;
    glDeleteTextures(1, &gluId);
    sharedData.glTextureId = -1;
}

void XPlaneUiDriver::stop() {
    monitorWindow.reset();
    vrWindow.reset();
    avionicsDevice.reset();
    cockpitPanel.reset();
    sharedData.brightnessRef.reset();
    sharedData.panelEnabledRef.reset();
    sharedData.panelPoweredRef.reset();
}

void XPlaneUiDriver::watchdog() {
    assert(currentWindow);
    currentWindow->watchdog();
    if (appCloseRequested) {
        currentWindow->destroy();
    }
}

void XPlaneUiDriver::toggleTablet() {
    assert(currentWindow);
    if (currentWindow->isActive()) {
        currentWindow->destroy();
    } else {
        appCloseRequested = false;
        currentWindow->create();
    }
}

void XPlaneUiDriver::resetWindowPosition() {
    assert(currentWindow);
    currentWindow->reposition();
}

void XPlaneUiDriver::onPlaneLoad(const std::filesystem::path & aircraftDir) {
    assert(currentWindow);
    currentWindow->onPlaneLoad();
    updateCockpitIntegrations(aircraftDir);
}

void XPlaneUiDriver::onVRswitch(bool enteringVR) {
    logger::info("VR mode switch notified: now %d", enteringVR);
    isVrEnabled = enteringVR;
    auto active = currentWindow->isActive();
    currentWindow->destroy();
    currentWindow = isVrEnabled ? static_cast<XPlaneBaseWindow *>(vrWindow.get()) : static_cast<XPlaneBaseWindow *>(monitorWindow.get());
    if (active) currentWindow->create();
    cockpitPanel->onVRswitch(isVrEnabled);
}

bool XPlaneUiDriver::isHeaderAppHidden() {
    return cockpitPanel->isHeaderAppHidden();
}

void XPlaneUiDriver::requestCloseWindow() {
    appCloseRequested = true;
}

void XPlaneUiDriver::blit(int32_t x1, int32_t y1, int32_t x2, int32_t y2, const uint32_t* data) {
    UiDriverBase::blit(x1, y1, x2, y2, data);
    sharedData.notifyRedraw();
}

void XPlaneUiDriver::leftClickFeed(bool pressed) {
    cockpitPanel->leftClickFeed(pressed);
}

void XPlaneUiDriver::mouseWheelFeed(int dir) {
    cockpitPanel->mouseWheelFeed(dir);
}

void XPlaneUiDriver::readPointerState(int &x, int &y, bool &pressed) {
    x = sharedData.mouseX;
    y = sharedData.mouseY;
    pressed = sharedData.mousePressed;
}

int XPlaneUiDriver::getWheelClicks() {
    int val = sharedData.wheelClicks;
    sharedData.wheelClicks = 0;
    return val;
}

int XPlaneUiDriver::onKeySniff(char c, XPLMKeyFlags flags, char vKey, void* ref) {
    XPlaneUiDriver *us = (XPlaneUiDriver *) ref;

    // ignore ctrl and other modifier keys
    if ((flags & xplm_OptionAltFlag) || (flags & xplm_ControlFlag)) {
        return 1;
    }

    // only do anything if the GUI currently wants keys, and there is an active display (window or panel)
    if (us->wantsKeyInput() && (us->currentWindow->isActive() || us->cockpitPanel->isActive() || us->avionicsDevice->isActive())) {
        if (flags & xplm_UpFlag) {
            return 0;
        }

        if (c == '\r') {
            c = '\n';
        }

        us->pushKeyInput(c);
        return 0;
    }
    return 1;
}

void XPlaneUiDriver::updateCockpitIntegrations(const std::filesystem::path &aircraftDir) {
    nlohmann::json avionicsConfig = nlohmann::json::object();
    nlohmann::json panelConfig    = nlohmann::json::object();

    try {
        auto cfgFile = aircraftDir / "AviTab.json";
        std::ifstream fin(cfgFile);
        nlohmann::json config;
        if (!aircraftDir.empty()) {
            fin >> config;
        }
        if (config.contains("avionics_device")) {
            avionicsConfig = config["avionics_device"];
            avionicsConfig["from_avitab_json"] = true;
        } else if (config.contains("panel")) {
            panelConfig = config["panel"];
        }
    } catch (const std::exception &e) {
    }

    avionicsDevice->onPlaneLoad(avionicsConfig);
    cockpitPanel->onPlaneLoad(panelConfig);
}

void XPlaneUiDriver::setBrightness(float b) {
    sharedData.brightness = b;
}

float XPlaneUiDriver::getBrightness() {
    return sharedData.brightness;
}

void XPlaneUiSharedData::correctRatio(int &left, int &top, int& right, int& bottom, bool center) {
    int curWidth = right - left;
    int curHeight = top - bottom;

    float ourRatio = (float) frameBufferHeight / frameBufferWidth;

    if (curWidth * ourRatio <= curHeight) {
        int newHeight = curWidth * ourRatio;
        if (center) {
            bottom += (curHeight - newHeight) / 2;
            top = bottom + newHeight;
        } else {
            bottom = top - newHeight;
        }
    } else {
        int newWidth = curHeight / ourRatio;
        if (center) {
            left += (curWidth - newWidth) / 2;
            right = left + newWidth;
        } else {
            right = left + newWidth;
        }
    }
}

void XPlaneUiSharedData::notifyRedraw() {
    std::lock_guard<std::mutex> lock(textureRedrawMutex);
    textureNeedsRedraw = true;
}

void XPlaneUiSharedData::redrawTexture() {
    std::lock_guard<std::mutex> lock(textureRedrawMutex);
    if (textureNeedsRedraw) {
        glTexSubImage2D(GL_TEXTURE_2D, 0,
                0, 0,
                frameBufferWidth, frameBufferHeight,
                GL_BGRA, GL_UNSIGNED_BYTE, frameBufferData);
        textureNeedsRedraw = false;
    }
}

void XPlaneUiSharedData::renderTexture(int left, int top, int right, int bottom) {
    // our window has a negative y-axis while OpenGL has a positive one
    glBegin(GL_QUADS);
    // map top left texture to bottom left vertex
    glTexCoord2i(0, 1);
    glVertex2i(left, bottom);
    // map bottom left texture to top left vertex
    glTexCoord2i(0, 0);
    glVertex2i(left, top);
    // map bottom right texture to top right vertex
    glTexCoord2i(1, 0);
    glVertex2i(right, top);
    // map top right texture to bottom right vertex
    glTexCoord2i(1, 1);
    glVertex2i(right, bottom);
    glEnd();
}

