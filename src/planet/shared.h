// C++ access to the GLSL noise and terrain functions in shaders/common, so CPU
// height queries match what the GPU generates.
#pragma once

#include "core/math.h"

namespace sh {

constexpr int NOCT = 26;

struct OctaveSet {
    vec3 base[NOCT]; // integer lattice base reduced mod 289
    vec3 frac[NOCT];
    vec3 up[3];      // the direction itself, in each of the three octave rotations
};

// The fixed per-octave rotations (shared with the GPU via uniforms).
const mat3& octaveRotation(int i); // i in 0..2
// Lattice coordinates of a direction for every octave, computed in double.
void computeOctaves(const dvec3& dir, OctaveSet& out);

struct Shape {
    float radius;
    float mountainHeight;
    float craterDensity;
    float volcanism;
    uint32_t seed;
    int type;
    int kMacro;
    float hills = 0.5f, plateaus = 0.0f, terraces = 0.0f, volcanoes = 0.0f;
};

// Evaluate with the octaves of a point (set via computeOctaves).
// Relief added to the macro elevation (all but rivers and craters):
// (height m, steep-rock mask, volcanic mask, plateau fraction).
vec4 surfaceRelief(const OctaveSet& o, const Shape& s, float elev, float rough, float moist, float sand, int kEnd,
                   float texelM = 0.0f, vec2 valley = vec2(0.0f), float flat = 0.0f, float karst = 0.0f, float riverland = 0.0f);
vec2 craterHeight(const OctaveSet& o, const Shape& s, int kStart, int kEnd, float texelM = 0.0f);
int craterStart(const Shape& s); // first crater octave not in the macro map
// River helpers shared with the chunk generator (see terrain_shared.glsl).
struct RiverHit { // as in terrain_shared.glsl
    vec4 a{1e30f, 1e30f, 0.0f, 0.0f};
    vec4 b{0.0f};
    vec4 c{-1e30f, 0.0f, 0.0f, 0.0f};
    vec4 d{0.0f};
};
RiverHit riverNearest(const RiverHit& best, vec3 q, vec3 up, vec4 a, vec4 b, vec4 lv, vec4 ex, float radius, float bandScale);
vec2 riverValley(const RiverHit& best);
// (height, water level, wetness, surface class)
vec4 riverCarve(float h, float water, float macroElev, const RiverHit& best, float plateauFrac, bool liquid, float pond,
                float texelM);
vec2 lakeShore(const OctaveSet& o, const Shape& s, float h, float water, float mask, float level);
float riverBandScale(const OctaveSet& o, const Shape& s);
float pondMask(const OctaveSet& o, const Shape& s, float texelM);
float duneHeight(const OctaveSet& o, const Shape& s, int kStart, int kEnd, float sandiness);
// Raw noise for CPU generators: octave k noise at the point.
float noiseAt(const OctaveSet& o, int k, uint32_t seed);
vec4 noiseDAt(const OctaveSet& o, int k, uint32_t seed);
vec2 craterAt(const OctaveSet& o, int k, uint32_t seed, float density);
vec2 cellularAt(const OctaveSet& o, int k, uint32_t seed);

} // namespace sh
