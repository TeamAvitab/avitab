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
#include <XPLM/XPLMNavigation.h>
#include <XPLM/XPLMPlugin.h>
#include <XPLM/XPLMPlanes.h>
#include <XPLM/XPLMScenery.h>
#include <XPLM/XPLMWeather.h>
#include <cassert>
#include <algorithm>
#include <stdexcept>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <sstream>
#include "XPlaneSimDriver.h"
#include "ui/xplane/XPlaneUiDriver.h"
#include "AviTabCore.h"
#include "Logger.h"
#include "platform/Platform.h"
#include "JsonConfig.h"

XPlaneSimDriver::XPlaneSimDriver()
:   isStarted(false), isEnabled(false)
{
    // Constructed in XPluginStart, which also calls start(). Initialisation is partly here, mostly in start().
    pluginPath = getPluginPath();
    xplanePrefsDir = findPreferencesDir();
    xplaneRootPath = getXPlanePath();
    aircraftPath = getXPlanePath(); // real, but bogus, path until first XPLM_MSG_PLANE_LOADED is received.

}

XPlaneSimDriver::~XPlaneSimDriver() {
    // by the time we reach this point all of the X-Plane resources should have been cleaned up
    // the only remaining stuff should be handled by smart pointers, so nothing explicit to do here
    logger::verbose("~XPlaneSimDriver");
}

void XPlaneSimDriver::start(std::shared_ptr<avitab::Settings> prefs, std::shared_ptr<avitab::AviTabCore> c, std::shared_ptr<XPlaneUiDriver> ui) {
    // Called once when the simulation is starting up.
    assert(!isStarted);
    assert(!isEnabled);
    core = c;
    uiDriver = ui;

    // X-Plane version specific services
    int xplmVersion;
    XPLMHostApplicationID hostId;
    XPLMGetVersions(&xplaneVersion, &xplmVersion, &hostId);
    if (xplmVersion >= 400) {
        getMetar = (GetMetarPtr) XPLMFindSymbol("XPLMGetMETARForAirport");
        getWeatherAtLoc = (GetWeatherPtr) XPLMFindSymbol("XPLMGetWeatherAtLocation");
    } else {
        getMetar = nullptr;
        getWeatherAtLoc = nullptr;
    }

    // Published datarefs exist for the lifetime of the plugin, whether enabled or disabled
    isInMenuRef = std::make_unique<xdata::DataRefExport<int>>("avitab/is_in_menu", this,
        [] (void *self) { return (reinterpret_cast<XPlaneSimDriver *>(self))->isInMenu; });

    mapLatitudeRef = std::make_unique<xdata::DataRefExport<float>>("avitab/map/latitude", this,
        [] (void *self) { return (reinterpret_cast<XPlaneSimDriver *>(self))->getMapLatitude(); });

    mapLongitudeRef = std::make_unique<xdata::DataRefExport<float>>("avitab/map/longitude", this,
        [] (void *self) { return (reinterpret_cast<XPlaneSimDriver *>(self))->getMapLongitude(); });

    mapZoomRef = std::make_unique<xdata::DataRefExport<int>>("avitab/map/zoom", this,
        [] (void *self) { return (reinterpret_cast<XPlaneSimDriver *>(self))->getMapZoom(); });

    mapVerticalRangeRef = std::make_unique<xdata::DataRefExport<float>>("avitab/map/vertical_range", this,
        [] (void *self) { return (reinterpret_cast<XPlaneSimDriver *>(self))->getMapVerticalRange(); });


    isStarted = true;
}

void XPlaneSimDriver::enable() {
    // create the flight loop, menus and commands when the plugin is enabled
    assert(isStarted);
    assert(!isEnabled);

    otherAircraftCount = 0; // until updated in the next flight loop

    // create the flight loop and schedule for callback
    assert(!flightLoopHandle);
    flightLoopHandle = createFlightLoop();
    XPLMScheduleFlightLoop(flightLoopHandle, -1, true);

    // create the menus
    createMenu("AviTab");
    addMenuEntry("Toggle Tablet", [this] { uiDriver->toggleTablet(); });
    addMenuEntry("Reset Position", [this] { resetWindowPosition(); });

    // create the commands
    createCommand("AviTab/toggle_tablet", "Toggle Tablet", [this] (CommandState s) { if (s == CommandState::START) uiDriver->toggleTablet(); });

    createCommand("AviTab/Home", "Home Button",[this] (CommandState s) { if (s == CommandState::START) core->commandShowApp(""); });
    createCommand("AviTab/app_charts", "Charts App", [this] (CommandState s) { if (s == CommandState::START) core->commandShowApp("charts"); });
    createCommand("AviTab/app_airports", "Airports App", [this] (CommandState s) { if (s == CommandState::START) core->commandShowApp("airports"); });
    createCommand("AviTab/app_routes", "Routes App", [this] (CommandState s) { if (s == CommandState::START) core->commandShowApp("routes"); });
    createCommand("AviTab/app_maps", "Maps App", [this] (CommandState s) { if (s == CommandState::START) core->commandShowApp("maps"); });
    createCommand("AviTab/app_plane_manual", "Plane Manual App", [this] (CommandState s) { if (s == CommandState::START) core->commandShowApp("manuals"); });
    createCommand("AviTab/app_notes", "Notes App", [this] (CommandState s) { if (s == CommandState::START) core->commandShowApp("notes"); });
    createCommand("AviTab/app_navigraph", "Navigraph App", [this] (CommandState s) { if (s == CommandState::START) core->commandShowApp("providers"); });
    createCommand("AviTab/app_about", "About App", [this] (CommandState s) { if (s == CommandState::START) core->commandShowApp("about"); });

    createCommand("AviTab/zoom_in", "Zoom In", [this] (CommandState s) { if (s == CommandState::START) core->commandZoomIn(); });
    createCommand("AviTab/zoom_out", "Zoom Out", [this] (CommandState s) { if (s == CommandState::START) core->commandZoomOut(); });
    createCommand("AviTab/recentre", "Recentre", [this] (CommandState s) { if (s == CommandState::START) core->commandRecentre(); });
    createCommand("AviTab/pan_left", "Pan left", [this] (CommandState s) { if (s == CommandState::START) core->commandPanLeft(); });
    createCommand("AviTab/pan_right", "Pan right", [this] (CommandState s) { if (s == CommandState::START) core->commandPanRight(); });
    createCommand("AviTab/pan_up", "Pan up", [this] (CommandState s) { if (s == CommandState::START) core->commandPanUp(); });
    createCommand("AviTab/pan_down", "Pan down", [this] (CommandState s) { if (s == CommandState::START) core->commandPanDown(); });

    createCommand("AviTab/chart_tab_next", "Chart tab next", [this] (CommandState s) { if (s == CommandState::START) core->commandTabNext(); });
    createCommand("AviTab/chart_tab_prev", "Chart tab previous", [this] (CommandState s) { if (s == CommandState::START) core->commandTabPrevious(); });

    // Direct control from panel integrations
    createCommand("AviTab/click_left", "Left click", [this] (CommandState s) { uiDriver->leftClickFeed((s == CommandState::START) || (s == CommandState::CONTINUE)); });
    createCommand("AviTab/wheel_up", "Wheel up", [this] (CommandState s) { if (s == CommandState::START) uiDriver->mouseWheelFeed(1); });
    createCommand("AviTab/wheel_down", "Wheel down", [this] (CommandState s) { if (s == CommandState::START) uiDriver->mouseWheelFeed(-1); });

    // Which plane is being flown?
    onPlaneLoad();

    resumeSimDriverJobs();

    isEnabled = true;
}

void XPlaneSimDriver::disable() {
    // destroy the flight loop, menus and commands when the plugin is disabled
    // (the plugin might get enabled again, or it might get stopped)
    assert(isStarted);
    assert(isEnabled);

    pauseSimDriverJobs();

    // destroy the commands and the menus
    destroyCommands();
    destroyMenu();

    // remove the flight loop, we don't need it while we're disabled!
    assert(flightLoopHandle);
    XPLMDestroyFlightLoop(flightLoopHandle);
    flightLoopHandle = nullptr;

    isEnabled = false;
}

void XPlaneSimDriver::stop() {
    // called just once before end of simulation, tidy up X-Plane resources
    assert(isStarted);
    assert(!isEnabled);

    // get rid of data references
    isInMenuRef.reset();
    mapLatitudeRef.reset();
    mapLongitudeRef.reset();
    mapZoomRef.reset();
    mapVerticalRangeRef.reset();

    isStarted = false;
}

void XPlaneSimDriver::onPlaneLoad() {
    char file[512];
    char path[512];
    XPLMGetNthAircraftModel(0, file, path);
    std::filesystem::path acf(path);
    std::lock_guard<std::mutex> lock(stateMutex);
    aircraftPath = acf.parent_path();
}

std::filesystem::path XPlaneSimDriver::getXPlanePath() {
    char buf[2048];
    XPLMGetSystemPath(buf);
    return std::filesystem::u8path(buf);
}

std::filesystem::path XPlaneSimDriver::getPluginPath() {
    XPLMPluginID ourId = XPLMGetMyID();
    char pathBuf[2048];
    XPLMGetPluginInfo(ourId, nullptr, pathBuf, nullptr, nullptr);
    char *filePart = XPLMExtractFileAndPath(pathBuf);
    return std::filesystem::u8path(std::string(pathBuf, 0, filePart - pathBuf)).parent_path();
}

std::filesystem::path XPlaneSimDriver::findPreferencesDir() {
    char pathBuf[2048];
    XPLMGetPrefsPath(pathBuf);
    char *filePart = XPLMExtractFileAndPath(pathBuf);
    return std::filesystem::u8path(std::string(pathBuf, 0, filePart - pathBuf));
}

XPLMFlightLoopID XPlaneSimDriver::createFlightLoop() {
    XPLMCreateFlightLoop_t loop;
    loop.structSize = sizeof(XPLMCreateFlightLoop_t);
    loop.phase = 0; // ignored according to docs
    loop.refcon = this;
    loop.callbackFunc = [] (float f1, float f2, int c, void *ref) -> float {
        if (!ref) {
            return 0;
        }
        auto *us = reinterpret_cast<XPlaneSimDriver *>(ref);
        try {
            auto interval = us->onFlightLoop(f1, f2, c);
            us->flightLoopErrorLogged = false;
            return interval;
        } catch (const std::exception &e) {
            if (!us->flightLoopErrorLogged) {
                logger::error("Exception in flight loop: %s", e.what());
            }
        } catch (...) {
            if (!us->flightLoopErrorLogged) {
                logger::error("Unknown exception in flight loop");
            }
        }
        // Never let an exception escape into XPLM. Retry next frame, without
        // flooding the log if the same data source remains unavailable.
        us->flightLoopErrorLogged = true;
        return -1;
    };

    XPLMFlightLoopID id = XPLMCreateFlightLoop(&loop);
    if (!id) {
        throw std::runtime_error("Couldn't create flight loop");
    }
    return id;
}

void XPlaneSimDriver::createMenu(const std::string& name) {
    XPLMMenuID pluginMenu = XPLMFindPluginsMenu();
    subMenuIdx = XPLMAppendMenuItem(pluginMenu, name.c_str(), nullptr, 0);

    if (subMenuIdx < 0) {
        throw std::runtime_error("Couldn't create our menu item");
    }

    subMenu = XPLMCreateMenu(name.c_str(), pluginMenu, subMenuIdx, [] (void *ctrl, void *cb) {
        XPlaneSimDriver *us = (XPlaneSimDriver *) ctrl;
        auto idx = reinterpret_cast<intptr_t>(cb);
        MenuCallback callback = us->menuCallbacks[idx];
        if (callback) {
            callback();
        }
    }, this);

    if (!subMenu) {
        XPLMRemoveMenuItem(pluginMenu, subMenuIdx);
        throw std::runtime_error("Couldn't create our menu");
    }
}

void XPlaneSimDriver::addMenuEntry(const std::string& label, MenuCallback cb) {
    menuCallbacks.push_back(cb);
    intptr_t idx = menuCallbacks.size() - 1;
    XPLMAppendMenuItem(subMenu, label.c_str(), reinterpret_cast<void *>(idx), 0);
}

void XPlaneSimDriver::destroyMenu() {
    if (subMenu) {
        XPLMDestroyMenu(subMenu);
        subMenu = nullptr;
        XPLMRemoveMenuItem(XPLMFindPluginsMenu(), subMenuIdx);
        subMenuIdx = -1;
    }
}

void XPlaneSimDriver::createCommand(const std::string& name, const std::string& desc, CommandCallback cb) {
    XPLMCommandRef cmd = XPLMCreateCommand(name.c_str(), desc.c_str());
    if (!cmd) {
        throw std::runtime_error("Couldn't create command: " + name);
    }

    RegisteredCommand cmdInfo;
    cmdInfo.callback = cb;
    cmdInfo.inBefore = true;
    cmdInfo.refCon = this;

    commandHandlers.insert(std::make_pair(cmd, cmdInfo));

    XPLMRegisterCommandHandler(cmd, handleCommand, true, this);
}

int XPlaneSimDriver::handleCommand(XPLMCommandRef cmd, XPLMCommandPhase phase, void* ref) {
    XPlaneSimDriver *us = reinterpret_cast<XPlaneSimDriver *>(ref);
    if (!us) {
        return 1;
    }

    CommandCallback f = us->commandHandlers[cmd].callback;
    if (f) {
        switch (phase) {
        case xplm_CommandBegin:     f(CommandState::START); break;
        case xplm_CommandContinue:  f(CommandState::CONTINUE); break;
        case xplm_CommandEnd:       f(CommandState::END); break;
        }
    }

    return 1;
}

void XPlaneSimDriver::destroyCommands() {
    for (auto &iter: commandHandlers) {
        XPLMUnregisterCommandHandler(iter.first, handleCommand, true, this);
    }
    commandHandlers.clear();
}

void XPlaneSimDriver::resetWindowPosition() {
    uiDriver->resetWindowPosition();
}

std::filesystem::path XPlaneSimDriver::getAirplanePath() {
    std::lock_guard<std::mutex> lock(stateMutex);
    return aircraftPath;
}

std::filesystem::path XPlaneSimDriver::getProgramPath() {
    return pluginPath;
}

std::filesystem::path XPlaneSimDriver::getDataRootPath() {
    return pluginPath;
}

std::filesystem::path XPlaneSimDriver::getSettingsDir() {
    return xplanePrefsDir;
}

std::filesystem::path XPlaneSimDriver::getFontDirectory() {
    return xplaneRootPath / "Resources"/"fonts";
}

std::filesystem::path XPlaneSimDriver::getFlightPlansPath() {
    return xplaneRootPath / "Output"/"FMS Plans";
}

std::filesystem::path XPlaneSimDriver::getXpNavDataRootPath() {
    return xplaneRootPath;
}

float XPlaneSimDriver::onFlightLoop(float elapsedSinceLastCall, float elapseSinceLastLoop, int count) {
    std::vector<world::Position> activeAircraftLocations;

    updatePlaneCount();

    // Use new TCAS scheme - index 0 is user - TCAS arrays also include user
    if (tcasAircraftCount > 1) {
        tcasLat = dataCache.getData("sim/cockpit2/tcas/targets/position/lat").floatVector;
        tcasLon = dataCache.getData("sim/cockpit2/tcas/targets/position/lon").floatVector;
        tcasPsi = dataCache.getData("sim/cockpit2/tcas/targets/position/psi").floatVector;
        tcasEle = dataCache.getData("sim/cockpit2/tcas/targets/position/ele").floatVector;

        const auto available = std::min({static_cast<size_t>(tcasAircraftCount),
            tcasLat.size(), tcasLon.size(), tcasPsi.size(), tcasEle.size()});
        const bool incomplete = available < static_cast<size_t>(tcasAircraftCount);
        if (incomplete && !tcasDataIncomplete) {
            logger::warn("Incomplete TCAS position arrays: using %zu of %d aircraft", available, tcasAircraftCount);
        }
        tcasDataIncomplete = incomplete;

        for (size_t i = 0; i < available; i++) {
            world::Position loc;
            loc = world::Position::fromGCSm(tcasLat.at(i), tcasLon.at(i), tcasPsi.at(i), tcasEle.at(i));
            activeAircraftLocations.push_back(loc);
        }
    } else {
        tcasDataIncomplete = false;
    }

    // Use old multiplayer scheme
    if (tcasAircraftCount == 1) {
        for (avitab::AircraftID i = 0; i <= otherAircraftCount; ++i) {
            try {
                world::Position loc;
                loc = world::Position::fromGCSm(dataCache.getLocationData(i, 0).doubleValue, dataCache.getLocationData(i, 1).doubleValue,
                        dataCache.getLocationData(i, 3).floatValue, dataCache.getLocationData(i, 2).doubleValue);
                activeAircraftLocations.push_back(loc);
            } catch (const std::exception &e) {
                // silently ignore to avoid flooding the log
                // can fail with TCAS override, more than 19 AI aircraft
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex);
        aircraftLocations = activeAircraftLocations;
        zuluTimeSecs = static_cast<unsigned int>(dataCache.getData("sim/time/zulu_time_sec").floatValue);
        localTimeSecs = static_cast<unsigned int>(dataCache.getData("sim/time/local_time_sec").floatValue);
    }

    notifyFrameDuration(dataCache.getData("sim/operation/misc/frame_rate_period").floatValue * 1000);

    runSimDriverCallbacks();
    uiDriver->watchdog();

    return -1;
}

avitab::AircraftID XPlaneSimDriver::getActiveAircraftCount() {
    std::lock_guard<std::mutex> lock(stateMutex);
    // Report the same bounded snapshot that getAircraftPosition() exposes.
    return static_cast<avitab::AircraftID>(aircraftLocations.size());
}

world::Position XPlaneSimDriver::getAircraftPosition(avitab::AircraftID id) {
    std::lock_guard<std::mutex> lock(stateMutex);
    if (id < aircraftLocations.size()) {
        return aircraftLocations[id];
    } else {
        return nullPosition;
    }
}

xdata::EnvData XPlaneSimDriver::getData(const std::string& dataRef) {
    std::promise<xdata::EnvData> dataPromise;
    auto futureData = dataPromise.get_future();

    runInSimDriver([&dataPromise, &dataRef, this] () {
        try {
            dataPromise.set_value(dataCache.getData(dataRef));
        } catch (...) {
            // transfer exceptions across the threads
            dataPromise.set_exception(std::current_exception());
        }
    });

    return futureData.get();
}

std::vector<float> XPlaneSimDriver::getMagneticVariations(std::vector<world::Location> &locs) {
    std::promise<std::vector<float>> dataPromise;
    auto futureData = dataPromise.get_future();

    auto startAt = std::chrono::steady_clock::now();
    runInSimDriver([&dataPromise, &locs] () {
        std::vector<float> mvs;
        for (auto loc : locs) {
            mvs.push_back(XPLMGetMagneticVariation(loc.latDegrees(), loc.lonDegrees()));
        }
        dataPromise.set_value(mvs);
    });

    auto res = futureData.get();
    auto duration = std::chrono::steady_clock::now() - startAt;
    LOG_INFO(0, "Time to get %d magnetic variations: %d millis", locs.size(),
             std::chrono::duration_cast<std::chrono::milliseconds>(duration).count());
    return res;
}

std::string XPlaneSimDriver::getMETARForAirport(const std::string &icao) {
    std::string metar, timestamp;
    if (getMetar) {
        std::promise<std::string> dataPromise;
        auto futureData = dataPromise.get_future();

        auto startAt = std::chrono::steady_clock::now();
        runInSimDriver([this, icao, &dataPromise] () {
            XPLMFixedString150_t buf;
            getMetar(icao.c_str(), &buf);
            dataPromise.set_value(std::string(buf.buffer));
        });

        metar = futureData.get();
        auto duration = std::chrono::steady_clock::now() - startAt;
        logger::verbose("Time to get METAR: %d millis",
            std::chrono::duration_cast<std::chrono::milliseconds>(duration).count());
    } else {
        // REFACTOR - if we decide to restore XP11 METAR, then we can do it here by scanning the METAR.rwx
        // using the runInSimDriver pattern above, and extracting the data directly
    }

    return metar;
}

int XPlaneSimDriver::getWeatherAtLocation(const world::Location &loc, const float &altitude, std::string& weather) {
    int detailed;
    XPLMWeatherInfo_t winfo;
    winfo.structSize = sizeof(XPLMWeatherInfo_t);

    std::stringstream str;
    str << std::fixed << std::setprecision(0);

    if (getWeatherAtLoc) {
        std::promise<std::pair<int, XPLMWeatherInfo_t>> dataPromise;
        auto futureData = dataPromise.get_future();

        auto startAt = std::chrono::steady_clock::now();
        runInSimDriver([this, &loc, &altitude, &dataPromise] () {
            int d;
            XPLMWeatherInfo_t w;
            w.structSize = sizeof(XPLMWeatherInfo_t);
            d = getWeatherAtLoc(loc.latDegrees(), loc.lonDegrees(), altitude, &w);
            dataPromise.set_value(std::make_pair(d, w));
        });
        std::tie(detailed, winfo) = futureData.get();
        auto duration = std::chrono::steady_clock::now() - startAt;
        logger::verbose("Time to get Weather: %d millis",
            std::chrono::duration_cast<std::chrono::milliseconds>(duration).count());
        str << "Wind ";
         if ((winfo.wind_spd_alt * world::MS_TO_KT) <= 3) {
            str << "calm,";
        } else {
            str << (float)(winfo.wind_dir_alt) << " °T " << (float)(winfo.wind_spd_alt * world::MS_TO_KT) << " kt,";
        }
        str << " Visibility ";
        if ((winfo.visibility / 1000 * world::KM_TO_NM) >= 10) {
            str << "10+ nm,";
        } else {
            str << (float)((winfo.visibility / 1000) * world::KM_TO_NM) << " nm,";
        }
        if (winfo.precip_rate_alt > 0) {
            str << " rain,";
        }
        int numOfCloudLayers = sizeof(winfo.cloud_layers) / sizeof(XPLMWeatherInfoClouds_t);
        str << " Clouds ";
        bool clearSkies = true;
        for (int i = 0; i < numOfCloudLayers; i++) {
            XPLMWeatherInfoClouds_t clouds;
            clouds = winfo.cloud_layers[i];
            logger::verbose("Cloud Coverage %d: %.3f", i, clouds.coverage);
            logger::verbose("        base %f; top %f",
                 std::round(clouds.alt_base * world::M_TO_FT),
                 std::round(clouds.alt_top * world::M_TO_FT));
            if (std::round(clouds.coverage * 100) > SKY_CLEAR) {
                clearSkies = false;
                str << cloudCoverageToText(clouds.coverage) << " at ";
                if (clouds.alt_base < 10000) {
                    str << (float)(std::round(clouds.alt_base * world::M_TO_FT / 100) * 100);
                } else {
                    str << (float)(std::round(clouds.alt_base * world::M_TO_FT / 1000) * 1000);
                }
                str << " ft, ";
            }
        }
        if (clearSkies) {
            str << "none, ";
        }
        str << " Temp./Dew " << (float)(winfo.temperature_alt) << "/" << (float)(winfo.dewpoint_alt) << " °C,";
        str << " QNH " << (float)(winfo.pressure_alt / 100);
    }
    weather = str.str();
    return detailed;
}

std::string XPlaneSimDriver::getNearestAirportId() {
    std::promise<std::string> dataPromise;
    auto futureData = dataPromise.get_future();

    runInSimDriver([this, &dataPromise] () {
        std::lock_guard<std::mutex> lock(stateMutex);
        float lat = 0.0, lon = 0.0;
        char nearestID[32] = {};
        if (aircraftLocations.size() > 0) {
            lat = aircraftLocations[0].latDegrees();
            lon = aircraftLocations[0].lonDegrees();
        }
        XPLMNavRef navRef = XPLMFindNavAid(nullptr, nullptr, &lat, &lon, nullptr, xplm_Nav_Airport);
        if (navRef != XPLM_NAV_NOT_FOUND) {
            XPLMGetNavAidInfo(navRef, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nearestID, nullptr, nullptr);
        }
        dataPromise.set_value(std::string(nearestID));
    });

    auto nearestId = futureData.get();
    return nearestId;
}

void XPlaneSimDriver::notifyIsInMenu(bool menu) {
    isInMenu = menu;
}

void XPlaneSimDriver::notifyMapConfiguration(float lat, float lon, int zoom, float vrange) {
    std::lock_guard<std::mutex> lock(stateMutex);
    mapLatitude = lat;
    mapLongitude = lon;
    mapZoom = zoom;
    mapVerticalRange = vrange;
}

unsigned int XPlaneSimDriver::getZuluTimeSeconds() {
    std::lock_guard<std::mutex> lock(stateMutex);
    return zuluTimeSecs;
}

unsigned int XPlaneSimDriver::getLocalTimeSeconds() {
    std::lock_guard<std::mutex> lock(stateMutex);
    return localTimeSecs;
}

float XPlaneSimDriver::getMapLatitude() {
    std::lock_guard<std::mutex> lock(stateMutex);
    return mapLatitude;
}

float XPlaneSimDriver::getMapLongitude() {
    std::lock_guard<std::mutex> lock(stateMutex);
    return mapLongitude;
}

int XPlaneSimDriver::getMapZoom() {
    std::lock_guard<std::mutex> lock(stateMutex);
    return mapZoom;
}

float XPlaneSimDriver::getMapVerticalRange() {
    std::lock_guard<std::mutex> lock(stateMutex);
    return mapVerticalRange;
}

std::string XPlaneSimDriver::cloudCoverageToText(const float coverage) {
    int c =  std::round(coverage * 100);
    std::string cloudLayer = "overcast";
    if (c <= SKY_CLEAR) {
        cloudLayer = "clear";
    } else if (c <= SKY_FEW) {
        cloudLayer = "few";
    } else if (c <= SKY_SCATTERED) {
        cloudLayer = "scattered";
    } else if (c <= SKY_BROKEN) {
        cloudLayer = "broken";
    }
    return cloudLayer;
}

void XPlaneSimDriver::updatePlaneCount() {
    int tmp1, active;
    XPLMPluginID tmp2;
    XPLMCountAircraft(&tmp1, &active, &tmp2);
    if (active > 0) {
        otherAircraftCount = active - 1;
        if (otherAircraftCount > xdata::MAX_AI_AIRCRAFT) {
            otherAircraftCount = xdata::MAX_AI_AIRCRAFT;
        }
    } else {
        otherAircraftCount = 0;
    }
    tcasAircraftCount = dataCache.getData("sim/cockpit2/tcas/indicators/tcas_num_acf").intValue;
}

bool XPlaneSimDriver::getLogToStdout() {
    try {
        auto config = std::make_unique<avitab::JsonConfig>(getDataRootPath() / "config.json");
        return config->getBool("/AviTab/logToStdOut");
    } catch(...) {
    }
    return false;
}

void XPlaneSimDriver::getMouseLoc(int &x, int &y) {
    bool ignored;
    uiDriver->readPointerState(x, y, ignored);
}
