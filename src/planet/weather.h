// The wind and storm model shared by the weather map (cloud_gen.comp, which
// gets the storm systems from here as uniforms) and everything that needs the
// wind on the CPU side: cloud drift, rain and snow, the HUD.
#pragma once

#include "core/math.h"

struct Body;

namespace weather {

// Weather patterns are advected by the zonal winds and blended between two
// overlapping epochs of this length (flow-map style), as in cloud_gen.comp.
constexpr double PERIOD = 3.0 * 86400.0;
constexpr int CYCLONES = 7; // per epoch: 5 mid-latitude, 2 tropical

struct Cyclone {
    vec3 center;    // body frame, in the epoch's advected frame
    float radius;   // angular e-folding radius (rad)
    float twist;    // signed rotation (rad) of the cloud pattern at the centre
    float vmax;     // peak wind speed (m/s)
};

// The storm systems of one epoch (epochs are k or k + 0.5).
void cyclones(const Body& b, double epoch, Cyclone out[CYCLONES]);

// Zonal angular speed (rad/s) at a latitude: easterly trades, westerlies,
// polar easterlies.
double zonalOmega(const Body& b, double lat);

// The two epochs blended at time t and the weight of the first.
void epochs(double t, double& ea, double& eb, double& wa, double& fa, double& fb);

// Horizontal wind (m/s, body frame) at a direction; heightFrac 0 is the ground
// (slowed by friction), 1 the cloud level.
dvec3 wind(const Body& b, const dvec3& dirB, double t, double heightFrac);

// Chance of a tornado (or its weaker kin) touching down within one cell of
// TORNADO_CELL m and one slot of TORNADO_SLOT s, from the weather there.
constexpr double TORNADO_CELL = 30000.0, TORNADO_SLOT = 1500.0;
enum class Vortex { None, Tornado, Waterspout, DustDevil };
struct VortexOdds {
    Vortex kind = Vortex::None;
    double chance = 0;   // per cell and slot
    double power = 0;    // 0..1: how violent the strongest can get
};
struct Site {
    float cover = 0, type = 0, precip = 0, storm = 0; // weather map
    float tempC = 15, rough = 0.2f;
    double latitude = 0;  // rad
    double sunUp = 0;     // sine of the sun's elevation
    bool water = false;
};
VortexOdds vortexOdds(const Body& b, const Site& s);
// Hail reaching the ground: 0..1.
double hailOdds(const Body& b, const Site& s);
// Repeatable random number in 0..1 for a place, a time and a purpose.
double chance01(uint32_t seed, int64_t x, int64_t y, int64_t slot, int salt);
// How fast things fall there compared to the Earth at sea level.
double fallScale(const Body& b);

} // namespace weather
