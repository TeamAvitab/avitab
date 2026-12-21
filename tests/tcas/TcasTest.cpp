// This file is part of the Avitab project. See the README and LICENSE for details.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include <XPLM/XPLMNavigation.h>
#include <XPLM/XPLMPlanes.h>
#include <XPLM/XPLMPlugin.h>
#include <XPLM/XPLMScenery.h>
#include "sim/xplane/XPlaneSimDriver.h"
#include "ui/xplane/XPlaneUiDriver.h"
#include "Logger.h"

namespace {

constexpr int unspecified = std::numeric_limits<int>::min();
const std::string countRef = "sim/cockpit2/tcas/indicators/tcas_num_acf";
const std::string positionPrefix = "sim/cockpit2/tcas/targets/position/";
const std::array<std::string, 4> components = {"lat", "lon", "psi", "ele"};

struct DataRef {
    XPLMDataTypeID type = xplmType_Float;
    double scalar = 0;
    std::vector<float> values;
    int sizeOverride = unspecified;
    int copiedOverride = unspecified;
};
std::map<std::string, DataRef> refs;
std::string missingRef;
XPLMCreateFlightLoop_t registeredLoop{};
int activeAircraft = 3;
int arrayReads = 0;
int accessor;
int menu;
int command;

void require(bool condition, const std::string &message) {
    if (!condition) throw std::runtime_error(message);
}

void setScalar(const std::string &name, XPLMDataTypeID type, double value) {
    refs[name].type = type;
    refs[name].scalar = value;
}

float positionValue(size_t component, size_t index) {
    const std::array<float, 4> base = {10, 20, 80, 1000};
    const std::array<float, 4> step = {0.1f, 0.2f, 1, 10};
    return base.at(component) + step.at(component) * index;
}

void setTraffic(int count, size_t size) {
    setScalar(countRef, xplmType_Int, count);
    for (size_t c = 0; c < components.size(); ++c) {
        auto &ref = refs[positionPrefix + components[c]];
        ref.type = xplmType_FloatArray;
        ref.values.resize(size);
        for (size_t i = 0; i < size; ++i) ref.values[i] = positionValue(c, i);
        ref.sizeOverride = ref.copiedOverride = unspecified;
    }
}

void initializeData() {
    setTraffic(3, 3);
    setScalar("sim/time/zulu_time_sec", xplmType_Float, 12345);
    setScalar("sim/time/local_time_sec", xplmType_Float, 23456);
    setScalar("sim/operation/misc/frame_rate_period", xplmType_Float, 0.02);
    setScalar("sim/flightmodel/position/latitude", xplmType_Double, 50);
    setScalar("sim/flightmodel/position/longitude", xplmType_Double, 8);
    setScalar("sim/flightmodel/position/elevation", xplmType_Double, 500);
    setScalar("sim/flightmodel/position/psi", xplmType_Float, 70);
    for (int i = 1; i <= 19; ++i) {
        const auto prefix = "sim/multiplayer/position/plane" + std::to_string(i);
        setScalar(prefix + "_lat", xplmType_Double, 50 + 0.1 * i);
        setScalar(prefix + "_lon", xplmType_Double, 8 + 0.1 * i);
        setScalar(prefix + "_el", xplmType_Double, 500 + i);
        setScalar(prefix + "_psi", xplmType_Float, 70 + i);
    }
}

struct Driver {
    XPlaneSimDriver sim;
    std::shared_ptr<XPlaneUiDriver> ui = std::make_shared<XPlaneUiDriver>();
    Driver() { sim.start(nullptr, nullptr, ui); sim.enable(); }
    ~Driver() { sim.disable(); sim.stop(); }
    float frame() { return registeredLoop.callbackFunc(0.02f, 0.02f, 1, registeredLoop.refcon); }
};

size_t logCount(const std::string &text) {
    std::ifstream file("AviTab.log");
    std::string log{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    size_t count = 0, pos = 0;
    while ((pos = log.find(text, pos)) != std::string::npos) { ++count; pos += text.size(); }
    return count;
}

void checkTraffic(Driver &driver, size_t expected) {
    require(driver.sim.getActiveAircraftCount() == expected, "Published count differs from available positions");
    for (size_t i = 0; i < expected; ++i) {
        auto position = driver.sim.getAircraftPosition(static_cast<avitab::AircraftID>(i));
        require(std::abs(position.latDegrees() - positionValue(0, i)) < 0.0001, "Wrong latitude");
        require(std::abs(position.lonDegrees() - positionValue(1, i)) < 0.0001, "Wrong longitude");
        require(std::abs(position.hdgDegrees() - positionValue(2, i)) < 0.0001, "Wrong heading");
        require(std::abs(position.alt_metres - positionValue(3, i)) < 0.0001, "Wrong elevation");
    }
}

void runTest(const std::string &mode) {
    initializeData();
    Driver driver;
    if (mode == "null-ref") {
        require(registeredLoop.callbackFunc(0, 0, 0, nullptr) == 0, "Null refcon should unschedule the callback");
        return;
    }
    if (mode == "missing-ref") {
        missingRef = positionPrefix + "lon";
        require(driver.frame() == -1 && driver.frame() == -1, "Missing ref must keep the callback scheduled");
        require(logCount("Exception in flight loop:") == 1, "Repeated errors flooded the log");
        require(logCount("Invalid ref: " + missingRef) == 1, "Missing-ref diagnostic lost the dataref name");
        checkTraffic(driver, 0);
        missingRef.clear();
        require(driver.frame() == -1, "Callback did not recover");
        checkTraffic(driver, 3);
        // The recovered frame rearms diagnostics; an error must preserve the
        // preceding snapshot until a subsequent traffic read succeeds.
        refs[positionPrefix + "lat"].sizeOverride = -1;
        require(driver.frame() == -1, "Later error escaped the callback");
        checkTraffic(driver, 3);
        require(logCount("Exception in flight loop:") == 2, "Recovery did not rearm the diagnostic");
        return;
    }
    if (mode == "std-exception" || mode == "unknown-exception") {
        driver.ui->onWatchdog = [mode] {
            if (mode == "std-exception") throw std::runtime_error("injected watchdog failure");
            throw 42;
        };
        require(driver.frame() == -1 && driver.frame() == -1, "Exception escaped the registered callback");
        const auto diagnostic = mode == "std-exception" ? "Exception in flight loop:" : "Unknown exception in flight loop";
        require(logCount(diagnostic) == 1, "Repeated callback errors flooded the log");
        driver.ui->onWatchdog = {};
        require(driver.frame() == -1, "Callback did not recover after an exception");
        driver.ui->onWatchdog = [] { throw std::runtime_error("another failure"); };
        require(driver.frame() == -1, "Error after recovery escaped");
        require(logCount("Exception in flight loop:") + logCount("Unknown exception in flight loop") == 2,
            "Recovery did not rearm callback diagnostics");
        return;
    }
    if (mode == "negative-size" || mode == "negative-read" || mode == "oversized-read") {
        auto &ref = refs[positionPrefix + "lat"];
        if (mode == "negative-size") ref.sizeOverride = -1;
        else ref.copiedOverride = mode == "negative-read" ? -1 : 4;
        require(driver.frame() == -1, "Invalid provider result escaped the callback");
        checkTraffic(driver, 0);
        require(logCount("Exception in flight loop:") == 1, "Invalid provider result was not diagnosed");
        setTraffic(3, 3);
        require(driver.frame() == -1, "Callback did not recover from invalid provider result");
        checkTraffic(driver, 3);
        return;
    }

    size_t expected = 3;
    if (mode == "requested-less") { setTraffic(2, 4); expected = 2; }
    if (mode == "capacity") { setTraffic(64, 64); expected = 64; }
    if (mode == "zero-count" || mode == "negative-count") {
        setTraffic(mode == "zero-count" ? 0 : -1, 3); expected = 0;
    }
    for (const auto &component : components) {
        if (mode == "short-" + component || mode == "empty-" + component) {
            expected = mode == "short-" + component ? 1 : 0;
            refs[positionPrefix + component].values.resize(expected);
        }
    }
    if (mode == "short-read" || mode == "zero-read") {
        expected = mode == "short-read" ? 2 : 0;
        refs[positionPrefix + "lat"].values.resize(expected);
        refs[positionPrefix + "lat"].sizeOverride = 3;
    }
    if (mode == "legacy") setTraffic(1, 3);
    int jobsRun = 0;
    driver.sim.runInSimDriver([&jobsRun] { ++jobsRun; });
    require(driver.frame() == -1, "Unexpected callback interval");
    require(jobsRun == 1 && driver.ui->watchdogCalls == 1, "Safe traffic update skipped normal frame work");
    require(driver.sim.getZuluTimeSeconds() == 12345 && driver.sim.getLocalTimeSeconds() == 23456,
        "Frame did not update simulator time");
    if (mode == "legacy") {
        require(driver.sim.getActiveAircraftCount() == 3, "Legacy count changed");
        auto ownship = driver.sim.getAircraftPosition(0);
        require(std::abs(ownship.latDegrees() - 50) < 0.0001 && ownship.alt_metres == 500,
            "Legacy ownship position changed");
        require(arrayReads == 0, "Legacy path unexpectedly read TCAS arrays");
    } else {
        checkTraffic(driver, expected);
        if (mode == "zero-count" || mode == "negative-count") {
            require(arrayReads == 0, "Non-positive count was treated as TCAS traffic");
        } else if (expected < 3 && mode != "requested-less") {
            require(driver.frame() == -1, "Repeated incomplete arrays failed");
            require(logCount("Incomplete TCAS position arrays:") == 1, "Incomplete-array warnings flooded the log");
            setTraffic(3, 3);
            driver.frame();
            checkTraffic(driver, 3);
            refs[positionPrefix + "lat"].values.clear();
            driver.frame();
            require(logCount("Incomplete TCAS position arrays:") == 2, "Array recovery did not rearm the warning");
            checkTraffic(driver, 0);
        }
    }
}

} // namespace

// Test SDK entry points, declared by the real SDK headers. Map entries remain
// stable so the production DataCache can cache their addresses across frames.
extern "C" {
XPLMDataRef XPLMFindDataRef(const char *name) {
    if (missingRef == name) return nullptr;
    auto it = refs.find(name);
    return it == refs.end() ? nullptr : &it->second;
}
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef ref) { return static_cast<DataRef *>(ref)->type; }
int XPLMGetDatai(XPLMDataRef ref) { return static_cast<int>(static_cast<DataRef *>(ref)->scalar); }
float XPLMGetDataf(XPLMDataRef ref) { return static_cast<float>(static_cast<DataRef *>(ref)->scalar); }
double XPLMGetDatad(XPLMDataRef ref) { return static_cast<DataRef *>(ref)->scalar; }
int XPLMGetDatavf(XPLMDataRef handle, float *out, int offset, int maximum) {
    auto &ref = *static_cast<DataRef *>(handle);
    if (!out) return ref.sizeOverride == unspecified ? static_cast<int>(ref.values.size()) : ref.sizeOverride;
    ++arrayReads;
    int copied = std::min(maximum, static_cast<int>(ref.values.size()) - offset);
    std::copy_n(ref.values.begin() + offset, copied, out);
    return ref.copiedOverride == unspecified ? copied : ref.copiedOverride;
}
int XPLMGetDatavi(XPLMDataRef, int *, int, int) { return 0; }
XPLMDataRef XPLMRegisterDataAccessor(const char *, XPLMDataTypeID, int,
    XPLMGetDatai_f, XPLMSetDatai_f, XPLMGetDataf_f, XPLMSetDataf_f, XPLMGetDatad_f, XPLMSetDatad_f,
    XPLMGetDatavi_f, XPLMSetDatavi_f, XPLMGetDatavf_f, XPLMSetDatavf_f, XPLMGetDatab_f, XPLMSetDatab_f,
    void *, void *) { return &accessor; }
void XPLMUnregisterDataAccessor(XPLMDataRef) {}
XPLMFlightLoopID XPLMCreateFlightLoop(XPLMCreateFlightLoop_t *loop) { registeredLoop = *loop; return &registeredLoop; }
void XPLMDestroyFlightLoop(XPLMFlightLoopID) {}
void XPLMScheduleFlightLoop(XPLMFlightLoopID, float, int) {}
void XPLMCountAircraft(int *total, int *active, XPLMPluginID *owner) { *total = 20; *active = activeAircraft; *owner = 1; }
void XPLMGetNthAircraftModel(int, char *file, char *path) { std::strcpy(file, "test.acf"); std::strcpy(path, "/offline/test.acf"); }
XPLMPluginID XPLMGetMyID() { return 1; }
void XPLMGetPluginInfo(XPLMPluginID, char *, char *file, char *, char *) { std::strcpy(file, "/offline/AviTab/64/test.xpl"); }
char *XPLMExtractFileAndPath(char *path) { return std::strrchr(path, '/') + 1; }
void XPLMGetPrefsPath(char *path) { std::strcpy(path, "/offline/preferences/X-Plane.prf"); }
void XPLMGetSystemPath(char *path) { std::strcpy(path, "/offline/"); }
void XPLMGetVersions(int *xp, int *sdk, XPLMHostApplicationID *host) { *xp = 124500; *sdk = 400; *host = xplm_Host_XPlane; }
void *XPLMFindSymbol(const char *) { return nullptr; }
XPLMMenuID XPLMFindPluginsMenu() { return &menu; }
int XPLMAppendMenuItem(XPLMMenuID, const char *, void *, int) { return 0; }
XPLMMenuID XPLMCreateMenu(const char *, XPLMMenuID, int, XPLMMenuHandler_f, void *) { return &menu; }
void XPLMDestroyMenu(XPLMMenuID) {}
void XPLMRemoveMenuItem(XPLMMenuID, int) {}
XPLMCommandRef XPLMCreateCommand(const char *, const char *) { return &command; }
void XPLMRegisterCommandHandler(XPLMCommandRef, XPLMCommandCallback_f, int, void *) {}
void XPLMUnregisterCommandHandler(XPLMCommandRef, XPLMCommandCallback_f, int, void *) {}
float XPLMGetMagneticVariation(double, double) { return 0; }
XPLMNavRef XPLMFindNavAid(const char *, const char *, float *, float *, int *, XPLMNavType) { return XPLM_NAV_NOT_FOUND; }
void XPLMGetNavAidInfo(XPLMNavRef, XPLMNavType *, float *, float *, float *, int *, float *, char *, char *, char *) {}
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    logger::init(std::filesystem::current_path());
    try { runTest(argv[1]); }
    catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
    catch (...) { std::cerr << "Non-standard exception escaped the registered callback\n"; return 1; }
    return 0;
}
