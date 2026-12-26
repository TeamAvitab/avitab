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

#include "sim/xplane/DataRefExport.h"
#include <XPLM/XPLMDisplay.h>
#include <nlohmann/json_fwd.hpp>
#include <memory>

struct XPlaneUiSharedData;

class XPlaneAvionicsDevice
{
public:
    XPlaneAvionicsDevice(XPlaneUiSharedData & data);
    ~XPlaneAvionicsDevice();

    void onPlaneLoad(const nlohmann::json &config);

    bool isAvailable() const { return deviceHandle != nullptr; }
    bool isActive() const; 

private:
    void create(bool powered);
    void destroy();

    void onDraw();
    bool onClick(int x, int y, XPLMMouseStatus status);
    bool onWheel(int x, int y, int wheel, int clicks);

private:
    XPlaneUiSharedData & common;

    // The power state of the avionics device state is exported as X-Plane data refs
    // which can be read/written by the integrating aircraft.
    std::unique_ptr<xdata::DataRefExport<int>> devicePoweredRef;
    int devicePowered = 0;

    // The rotation angle of the avionics device is exported as X-Plane data refs
    // which should be written by the integrating aircraft so that Avitab can resize its
    // canvas in reponse. (NB this is a placeholder for future implementation.)
    std::unique_ptr<xdata::DataRefExport<int>> deviceRotationRef;
    int deviceRotation = 0; // 0 indicates traditional landscape orientation, 90 indicates portrait (clockwise), etc

    // This lets other plugins know if the avionics device exists.
    std::unique_ptr<xdata::DataRefExport<int>> supportedRef;

    // XPLMCreateAvionicsEx needs XPLM410 (X-Plane 12.1+); it is looked up at runtime so
    // the plugin still loads and works on older versions.
    using CreateAvionicsPtr = XPLMAvionicsID(*)(XPLMCreateAvionics_t *);
    CreateAvionicsPtr xplmCreateAvionics = nullptr;

    using DestroyAvionicsPtr = void(*)(XPLMAvionicsID);
    DestroyAvionicsPtr xplmDestroyAvionics = nullptr;

    using IsAvionicsBoundPtr = int(*)(XPLMAvionicsID);
    IsAvionicsBoundPtr xplmIsAvionicsBound = nullptr;

    std::string deviceId, deviceName;
    int deviceWidth, deviceHeight;
    XPLMAvionicsID deviceHandle = nullptr;

};
