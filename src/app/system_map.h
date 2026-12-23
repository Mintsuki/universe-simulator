// The system view: a map of the whole star system one can turn and zoom, with the orbits
// of planets, moons, asteroids and comets, the belts, and everything on its way round.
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
        std::string clock;
        std::function<void()> time;        // draws the buttons that rule time
        std::function<void()> list;        // draws the list of the bodies
        std::function<std::string(double)> distance; // m, for people
    };
    struct Result {
        uint64_t select = 0;               // a body was picked
        bool visit = false;                // go to it
    };
    bool visible = false;
    Result draw(const Context& c);
    // Puts a body in the middle; span: how much the window shows from top to bottom (m, 0: as fits).
    void focus(uint64_t id, double span = 0);
    void whole() { wantWhole_ = true; }
    void tilt(double yawDeg, double pitchDeg) { yaw_ = yawDeg, pitch_ = pitchDeg; }
    bool even = true;                      // distances squeezed, so that near and far planets both show

private:
    const StarSystem* of_ = nullptr;
    uint64_t star_ = 0;
    uint64_t focus_ = 0;
    double yaw_ = 30, pitch_ = 52;         // degrees; 90: from straight above
    double span_ = 0, spanTo_ = 0;         // (follows spanTo_ smoothly)
    dvec3 middle_{0};                      // of the view, in the squeezed space of the map
    vec2 pan_{0};                          // pixels
    dvec3 north_{0, 0, 1}, east_{1, 0, 0}; // of the plane of the system
    double unit_ = 1;                      // distance where the squeezing sets in (m)
    bool wantWhole_ = true, dragged_ = false;
    uint64_t hovered_ = 0, clicked_ = 0;   // under the cursor; and of a click that may become a double one
    double clickedAt_ = 0;
    bool moons_ = true, asteroids_ = true, comets_ = true, belts_ = true, names_ = true;
    std::vector<std::vector<BeltDot>> dots_;
    double dotsAt_ = 0;
    std::vector<std::vector<vec3>> dotPos_; // on the map
    double dotPosAt_ = -1e300;
    bool dotPosEven_ = false;
    dvec3 squeeze(const dvec3& p) const;    // place relative to the star, to the map
    void enter(const StarSystem& s, double t);
};
