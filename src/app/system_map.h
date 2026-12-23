// The system view: a map of the whole star system, true to scale, which one can shift, turn
// and zoom, with the orbits of planets, moons, asteroids and comets, and all of them on their way.
#pragma once

#include "core/math.h"
#include "system/system.h"
#include <functional>
#include <string>
#include <vector>

struct ImVec2;

class SystemMap {
public:
    struct Context {
        const StarSystem* sys;
        double simTime;
        dvec3 camera;                      // relative to the origin of the system (m)
        uint64_t selected;                 // id of the body selected, 0 none
        int clicks;                        // how many quick clicks the last one made
        std::string clock;
        std::function<void()> time;        // draws the buttons that rule time
        std::function<void()> list;        // draws what is beside the map: the list of the bodies
        std::function<std::string(double)> distance; // m, for people
    };
    struct Result {
        bool picked = false;               // clicked: select this body, or nothing
        uint64_t select = 0;
        bool visit = false;                // double clicked: go to it
    };
    bool visible = false;
    Result draw(const Context& c);
    // Puts a body in the middle; span: how much the window shows from top to bottom (m, 0: as before).
    void focus(uint64_t id, double span = 0);
    void whole() { wantWhole_ = true; }
    void tilt(double yawDeg, double pitchDeg) { yaw_ = yawDeg, pitch_ = pitchDeg; }
    void zoom(double factor);              // about the middle of the window

private:
    const StarSystem* of_ = nullptr;
    uint64_t star_ = 0;
    uint64_t focus_ = 0, wanted_ = 0;      // the body the view keeps up with (0: the star); one to be put in the middle
    double wantSpan_ = 0;
    bool asked_ = false;                   // it was asked for, not just zoomed on to
    double yaw_ = 30, pitch_ = 52;         // degrees; 90: from straight above
    double span_ = 0, spanTo_ = 0;         // (follows spanTo_ smoothly)
    dvec3 middle_{0}, lag_{0};             // of the view, round the star (m); how far it still is from the body it follows
    dvec2 pan_{0}, zoomAt_{0};             // pixels: that body from the middle of the window; what stays put in zooming
    dvec3 north_{0, 0, 1}, east_{1, 0, 0}; // of the plane of the system
    bool wantWhole_ = true;
    uint64_t hover_ = 0;                   // the body under the cursor
    bool moons_ = true, asteroids_ = true, comets_ = true, names_ = true;
    void enter(const StarSystem& s);
};
