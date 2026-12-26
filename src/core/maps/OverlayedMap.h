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

#include <memory>
#include <functional>
#include "image/stitcher/Stitcher.h"
#include "image/TTFStamper.h"
#include "nav/routing/Route.h"
#include "SimDriver.h"
#include "OverlayHelper.h"
#include "OverlayConfig.h"
#include "OverlayedNode.h"
#include "OverlayedRoute.h"
#include "OverlayHighlight.h"

namespace maps {

class AircraftIcons;

class OverlayedMap : public IOverlayHelper {
public:
    using OverlaysDrawnCallback = std::function<void(void)>;
    using GetRouteCallback = std::function<std::shared_ptr<navdb::Route>(void)>;
    using GetMagneticVariationsCallback = std::function<std::vector<float>(std::vector<world::Location> &)>;

    OverlayedMap(std::shared_ptr<img::Stitcher> stitchedMap, std::shared_ptr<OverlayConfig> overlays);
    void setRedrawCallback(OverlaysDrawnCallback cb);
    void setGetRouteCallback(GetRouteCallback cb);
    void setGetMagneticVariationsCallback(GetMagneticVariationsCallback cb);
    void setNavWorld(std::shared_ptr<navdb::NavDatabase> world);

    void mouseClick(int px, int py);
    void pan(int dx, int dy);

    bool centerOnLocation(const world::Location &loc); // was centerOnWorldPos
    void setPlaneLocations(std::vector<world::Position> &locs, bool followPlane = false);
    // true: rotate the map so the user's aircraft points up, false: north up
    void setTrackUp(bool enable);
    world::Location getCenterLocation();
    float getVerticalRange() const;

    void forceRedraw() { redraw = true; }
    void updateImage();
    void zoomIn();
    void zoomOut();
    // Zooms one level in/out keeping the map point under the pointer where it is
    // dx, dy: pointer offset in pixels from the centre of the displayed (possibly rotated) map.
    void zoomAt(bool in, int dx, int dy);

    bool isCalibrated() const;
    void beginCalibration();
    void setCalibrationPoint1(const world::Location &loc);
    void setCalibrationPoint2(const world::Location &loc);
    void setCalibrationPoint3(const world::Location &loc);
    void setCalibrationAngle(double angle);
    int getCalibrationStep() const;
    std::string getCalibrationReport() const;

    // Call periodically to refresh tiles that were pending
    void doWork();

    // IOverlayHelper functions
    int getMapDensity() const override;
    virtual double getMapWidthNM() const override;
    int getZoomLevel() const override;
    int getMaxZoomLevel() const override;
    double getNorthOffset() const override;
    std::shared_ptr<img::Image> getMapImage() override;
    bool isAreaVisible(int xmin, int ymin, int xmax, int ymax) const override;
    void fastPolarToCartesian(float radius, int angleDegrees, double& x, double& y) const override;
    std::pair<int, int> locationToPixel(const world::Location&) const override;
    std::pair<int, int> locationToPixel(const world::Location&, int zoomLevel) const override;
    float getMagneticVariation(const world::Location&) const override;

private:
    // Highlighted nodes
    enum { LAST_CLICK, USER_PLANE, MAP_CENTER, NUM_HIGHLIGHT_NODES }; // last click, user's plane, map-center
    OverlayHighlight highlights[NUM_HIGHLIGHT_NODES]; // last click, user's plane, map-center

private:
    std::shared_ptr<img::Image> mapImage;
    std::shared_ptr<img::TileSource> tileSource;
    std::shared_ptr<img::Stitcher> stitcher;
    std::shared_ptr<OverlayConfig> overlayConfig;
    AircraftIcons *planeIcons;
    img::TTFStamper copyrightStamp;

    // current map display attributes, updated on each frame
    world::Location swCorner, neCorner;
    world::Location densitySW, densityNE;
    double mapWidthNM;
    double mapScaleNMperPixel;

    int maxNodeDensity;

    int lastClickX, lastClickY;
    void invalidateLastClick() { lastClickX = lastClickY = -1; }

    OverlaysDrawnCallback onOverlaysDrawn;

    using NavNodeToOverlayMap = std::map<const navdb::Node *, std::shared_ptr<OverlayedNode>>;
    std::shared_ptr<NavNodeToOverlayMap> overlayNodeCache;

    std::unique_ptr<OverlayedRoute> overlayedRoute;
    GetRouteCallback getRoute;

    // Getting the magnetic variation from X-Plane blocks until the next sim frame, so the values
    // are fetched in one batch for the new nodes in view and cached for good. The cache is keyed
    // by (lat, lon), so it is shared by all maps and survives a reload of the NAV database.
    GetMagneticVariationsCallback getMagneticVariations;
    static std::map<std::pair<double, double>, float> magneticVariationCache;
    void fetchMagneticVariations(const NavNodeToOverlayMap &nodes);

    float sinTable[360];
    float cosTable[360];

    std::shared_ptr<navdb::NavDatabase> navWorld;
    std::vector<world::Position> planeLocations;
    bool trackUp = false;

    bool redraw = false;

    int calibrationStep = 0;

    void drawOverlays();
    bool applyTrackUpRotation();
    // In track-up mode the overlays are drawn after the map has been rotated, directly onto the
    // target image, so that text and symbols stay upright. The overlay classes then get pixel
    // positions and headings in that rotated frame, via the IOverlayHelper functions.
    bool overlaysOnScreen() const;
    std::shared_ptr<img::Image> overlayImage() const;
    void drawAircraftOverlay();
    void drawOtherAircraftOverlay();
    void drawNavWorldOverlays();
    void drawCalibrationOverlay();
    void drawScale();
    void drawCompass();
    void drawRoute();

    std::shared_ptr<OverlayedNode> makeOverlayedNode(const navdb::Node *);
    bool isOverlayConfigured(const navdb::Node *) const;

    void updateMapAttributes();
    world::Location pixelToLocation(int px, int py) const;
    float cosDegrees(int angleDegrees) const;
    float sinDegrees(int angleDegrees) const;
    void polarToCartesian(float radius, float angleRadians, double& x, double& y);

private:
    // these numbers tune what and how overlays are displayed, mainly based on the
    // densest region within the visible map.
    static constexpr const int MAX_VISIT_OBJECTS_IN_FRAME = 30000;
    static constexpr const int DENSITY_LIMIT_AIRFIELDS = 15000;
    static constexpr const int DENSITY_LIMIT_NAVAIDS = 6000;
    static constexpr const int DENSITY_LIMIT_FIXES = 3000;
    static constexpr const int DENSITY_LIMIT_SHOW_TEXT = 400;
    static constexpr const int DENSITY_LIMIT_DETAILED_TEXT = 200;
    // user fixes are generally shown unless significantly zoomed out
    static constexpr const int MAPWIDTH_LIMIT_USERFIXES = 2000;

    static constexpr const int MAX_NM_PER_DEGREE = 60; // at the equator, OK for our needs
    static constexpr const int MAX_ILS_RANGE_NM = 18; // 18nm is max ILS range in XP11 dataset
};

} /* namespace maps */
