// The weather of gas and ice giants at any time: what drifts, grows and dies in their clouds.
// Worked out from the clock alone, so that it is the same however one gets there.
#pragma once

#include "core/math.h"
#include <vector>

struct Body;

namespace giants {

constexpr int VORTICES = 14, PLUMES = 5, CYCLONES = 9; // (the shader has room for as many)

struct Vortex {
    double lat = 0, lon = 0;  // rad
    float radius = 0;         // rad
    float spin = 0;           // how far it has turned (rad)
    float strength = 0;       // 0..1: it forms and fades
    float red = 0;            // 0 white .. 1 brick red (giants), or dark (ice giants)
    float squash = 1.8f;      // how much longer than high it is
};

// A convective outbreak: a tower of white cloud from the depths, whose top the shear of the jets
// tears into a wake that in time runs right round the planet.
struct Plume {
    double lat = 0, lon = 0;  // of its head (rad)
    float wake = 0;           // length of the wake (rad), to the east if positive
    float width = 0;          // rad
    float strength = 0;       // 0..1
    float fresh = 0;          // 0..1: how strong the updraught still is (white head, lightning)
};

struct Weather {
    Vortex vortex[VORTICES];
    Plume plume[PLUMES];
    vec4 cyclone[2][CYCLONES];       // round the poles (north, south): place (rad from the pole), size (rad), how far turned
    int cyclones[2] = {0, 0};
    bool hexagon[2] = {false, false};
    float hexTurn[2] = {0, 0};
    float murkTurn = 0;              // the haze over the poles
    float belts = 0;                 // clock of the belts' colours (years)
};

// Belts (dark) and zones (bright) lie one beside the other between the poles. Each drifts round the planet
// as a whole, at a speed of its own; where two of them meet the wind changes from one to the other.
constexpr int BANDS = 44;
struct Band {
    double spin = 0;      // how fast it goes round (rad/s)
    float hue = 0;        // place in the planet's palette (0..1)
    float bright = 1;
    float restless = 1;   // how much it is stirred up
    float high = 0;       // how high and closed its clouds are: -1 one looks into the depths .. 1
};
// Where a latitude lies among them: the number of the band (0..BANDS - 1) plus how far across it.
double bandAt(const Body& b, double lat);
Band band(const Body& b, int k, double t);
// Angular speed of the wind at a latitude (rad/s).
double jet(const Body& b, double lat);
Weather weather(const Body& b, double t);

// The height the clouds are measured by (m): about the scale height of the gas. The tops of ordinary ones
// are at the datum (1 bar), the lower deck starts some 2.6 of it below.
double cloudUnit(const Body& b);
// There is no ground, but nobody gets deeper than this (m, negative).
double lowest(const Body& b);
// How far the sky one flies in has taken over from the globe seen from afar, at a height over the datum: 0..1.
double nearness(const Body& b, double altitude);

// A thunderstorm, a tower that spreads into an anvil and falls apart again within half a day.
struct Cell {
    dvec3 dir;                   // body frame
    float radius = 0;            // of the tower (m)
    float tower = 0;             // 0..1: how far it has grown
    float anvilRadius = 0, anvil = 0; // m; 0..1
    float seed = 0;
    double age = 0;              // 0..1
};
// Those within reach (m) of a direction, the nearest first.
void cells(const Body& b, double t, const dvec3& at, double reach, std::vector<Cell>& out);

}
