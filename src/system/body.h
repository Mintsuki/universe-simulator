// Bodies of a star system: stars, planets and moons with their physical
// parameters, surface/atmosphere descriptions and N-body state.
#pragma once

#include "core/math.h"
#include "universe/stars.h"
#include <string>
#include <vector>
#include <memory>

enum class BodyType : int {
    Star = 0,
    GasGiant,
    IceGiant,
    Terrestrial, // Earth-like with liquid water and life
    Ocean,
    Desert,      // Mars-like or hot dry worlds
    Ice,
    Barren,      // airless cratered rock
    Volcanic,    // Io-like
    Lava,
    Venusian,
    Titan,       // hydrocarbon seas under orange haze
    Asteroid,    // small, irregular lumps of rock, metal or ice (also as moons)
    Comet,       // nuclei of ice and dust
    Count
};

// Where a small body belongs (see system/small_bodies.h).
enum class SmallKind : int { None = 0, IrregularMoon, InnerMoon, Belt, Trojan, Stray, Distant, Comet, LongComet };

const char* bodyTypeName(BodyType t);
inline bool isGiant(BodyType t) { return t == BodyType::GasGiant || t == BodyType::IceGiant; }
inline bool isRocky(BodyType t) { return t != BodyType::Star && t != BodyType::GasGiant && t != BodyType::IceGiant; }

// The kind of ground the terrain shaders know it as.
inline int surfaceType(BodyType t) { return t == BodyType::Asteroid || t == BodyType::Comet ? (int)BodyType::Barren : (int)t; }

struct Atmosphere {
    bool present = false;
    double pressure = 0;      // bar at datum
    double height = 0;        // top of atmosphere above datum (m)
    double scaleHeightR = 8000;
    double scaleHeightM = 1200;
    vec3 rayleigh{0};         // scattering per metre at datum
    vec3 mie{0};              // scattering per metre at datum
    vec3 mieAbsorb{0};        // absorption per metre at datum
    vec3 ozone{0};            // absorption per metre, peaked layer
    vec3 fineHaze{0};         // what haze too fine to be seen takes out of low sunlight, per metre at datum (scale height 2500 m)
    float mieG = 0.76f;
    // Weather layer
    bool clouds = false;
    float cloudCover = 0.5f;  // 0..1
    float cloudHeight = 3000; // m above datum
    float cloudThickness = 4000;
    vec3 cloudColor{1.0f};
    float stormFrequency = 0.5f;
    float windSpeed = 1.0f;
    bool opaqueDeck = false;  // Venus-like cloud deck
};

// Parameters for procedural surfaces (rocky bodies) and cloud bands (giants).
struct SurfaceParams {
    uint32_t seed = 0;
    float waterFraction = 0;    // fraction of surface covered by liquid
    int liquid = 0;             // 0 none, 1 water, 2 hydrocarbons, 3 lava
    float mountainHeight = 6000;// m, relief scale
    float roughness = 1.0f;
    float continentScale = 1.0f;
    int plates = 12;
    float craterDensity = 0;    // 0..1
    float erosion = 1.0f;       // fluvial erosion strength (0 = none)
    float rainfall = 1.0f;
    bool life = false;
    float volcanism = 0;        // emissive volcanic activity
    float iceCap = 0;           // extra polar ice
    // Geology mix, 0..1 each (see PlanetShape in shaders/common/terrain_shared.glsl).
    float hills = 0.5f, plateaus = 0.3f, terraces = 0.3f, volcanoes = 0.05f;
    float meanTempC = 15;       // mean surface temperature
    float tempRangeC = 60;      // equator-pole difference
    vec3 rockColor{0.45f, 0.4f, 0.35f};
    vec3 rockColor2{0.3f, 0.27f, 0.24f};
    vec3 sandColor{0.76f, 0.68f, 0.5f};
    vec3 liquidColor{0.02f, 0.08f, 0.15f};
    vec3 vegColor{0.12f, 0.22f, 0.07f};
    vec3 iceColor{0.9f, 0.93f, 0.97f};
    // Giants
    vec3 bandColors[4];
    float bandCount = 12;
    float turbulence = 1.0f;
    int storms = 1;
};

struct Body {
    uint64_t id = 0;
    std::string name;
    BodyType type = BodyType::Barren;
    int parent = -1;          // index of the body it orbits (-1: system barycentre)
    int level = 0;            // 0 star, 1 planet, 2 moon
    double mass = 0;          // kg
    double radius = 0;        // m (mean / datum)
    double gm() const { return units::G * mass; }
    double j2 = 0;            // how much it bulges at its equator, as its spin makes it (what that does to moons)
    // Nothing of it sticks out farther than so many radii.
    double reach() const { return small ? 2.6 : 1.3; }

    // N-body state, world axes, relative to the system origin.
    dvec3 pos{0}, vel{0};
    bool alive = true;

    // Rotation
    dvec3 spinAxis{0, 0, 1};  // world axes
    double rotPeriod = 86400; // seconds (negative: retrograde)
    double rotPhase = 0;
    bool tidallyLocked = false;
    double tumblePeriod = 0;  // s: its axis of rotation itself goes round tumbleAxis (0: it does not)
    dvec3 tumbleAxis{0, 0, 1};
    dquat orientation(double t) const; // body frame -> world
    dquat axisFrame;                   // maps +Z to the spin axis

    // Stars
    StarDesc star;            // valid when type == Star
    double luminosity = 0;    // W
    double temperature = 0;   // K (stars: photosphere; planets: mean surface)

    // Black holes and neutron stars (see system/compact.h)
    double spin = 0;                         // J c / (G M^2)
    double diskInner = 0, diskOuter = 0;     // accretion disk (m), 0: none
    double mdot = 0, eddington = 0;          // accretion rate (kg/s; fraction of the limit)
    double magTilt = 0;                      // magnetic axis of a neutron star (rad from the spin)
    float jet = 0;                           // brightness of jets or beams

    // Small bodies: feel the gravity of the others, pull on none.
    bool small = false;
    SmallKind smallKind = SmallKind::None;
    std::string group;        // belt or family it belongs to
    std::string stuff;        // what it is made of
    vec3 shapeAxes{1.0f};     // semi-axes over the mean radius
    float lumpy = 0;          // 0 round .. 1 any shape
    float lobe = 0;           // size of a second lobe stuck to the first (0: none)
    double active = 0;        // comets: how much of the surface gives off gas and dust

    // Initial orbital elements (for information)
    double sma = 0, ecc = 0, inc = 0;
    std::string inStep;       // "3:2 with ...": goes round in step with its neighbour
    double albedo = 0.3;

    Atmosphere atm;
    SurfaceParams surf;
    bool rings = false;
    double ringInner = 0, ringOuter = 0;
    vec3 ringColor{0.8f, 0.75f, 0.65f};
    uint32_t ringSeed = 0;
};

const char* bodyTypeDescription(const Body& b);
