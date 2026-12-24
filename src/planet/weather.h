// The wind and storm model shared by the weather map (cloud_gen.comp, which
// gets the storm systems from here as uniforms) and everything that needs the
// wind on the CPU side: cloud drift, rain and snow, the HUD.
#pragma once

#include "core/math.h"
#include <memory>

struct Body;
class StarSystem;
class PlanetMacro;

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
    float strength; // 0..~1.2: how well the sea has fed it so far (already in vmax)
};

// The seasons, from the tilt of the axis and the orbit: how far temperatures
// stand from their yearly mean, by latitude (south pole to north pole). Land
// follows the sun within weeks and swings widely, lakes lag behind, and the sea
// takes months and hardly changes.
constexpr int SEASON_N = 33;
struct Season {
    vec4 t[SEASON_N]{};      // C: land, sea, lakes; and the trend of the land (-1 cooling .. 1 warming)
    double tilt = 0;         // obliquity to the orbit (rad)
    double declination = 0;  // latitude the sun stands over (rad)
    double airDecl = 0;      // the same as the air has followed it (rad)
    double phase = 0;        // 0 northern spring equinox, 0.25 summer solstice, ...
    double year = 0;         // s
    vec4 at(double lat) const;
};
Season season(const StarSystem& sys, int index);

// Tells the model what lies under the weather of a body (its climate and seas).
void setSurface(uint64_t body, std::shared_ptr<const PlanetMacro> macro, const Season& season);

// The storm systems of one epoch (epochs are k or k + 0.5) at time t. Tropical
// storms grow over warm seas (above 26 C) and die over land and cold water;
// the depressions of the middle latitudes are deeper in winter and over water.
void cyclones(const Body& b, double epoch, double t, Cyclone out[CYCLONES]);

// Zonal angular speed (rad/s) at a latitude: easterly trades, westerlies,
// polar easterlies.
double zonalOmega(const Body& b, double lat);

// The two epochs blended at time t and the weight of the first.
void epochs(double t, double& ea, double& eb, double& wa, double& fa, double& fb);

// Dust storms of a desert world at time t. Several times a year one starts somewhere, grows for days and
// settles again; now and then the dust it lifts heats the air so much that it runs away and hides the
// whole planet for weeks.
struct DustStorm {
    vec3 center{1, 0, 0}; // body frame
    float radius = 0;     // how far it has spread (rad)
    float amount = 0;     // 0..1: how thick it is
};
constexpr int DUST_STORMS = 3;
void dustStorms(const Body& b, double t, DustStorm out[DUST_STORMS]);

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
    float tempC = 15, rough = 0.2f; // (of the air)
    float humidity = 0.7f;
    float waterC = 15;    // of the water, where there is any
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
