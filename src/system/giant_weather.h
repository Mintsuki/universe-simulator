// The weather of gas and ice giants at any time: what drifts, grows and dies in their clouds.
// Worked out from the clock alone, so that it is the same however one gets there.
#pragma once

#include "core/math.h"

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

// Angular speed of the jets at a latitude (rad/s).
double jet(const Body& b, double lat);
Weather weather(const Body& b, double t);

}
