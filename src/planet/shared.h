// C++ access to the GLSL noise and terrain functions in shaders/common, so CPU
// height queries match what the GPU generates.
#pragma once

#include "core/math.h"

namespace sh {

constexpr int NOCT = 26;

struct OctaveSet {
    vec3 base[NOCT]; // integer lattice base reduced mod 289
    vec3 frac[NOCT];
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
};

// Evaluate with the octaves of a point (set via computeOctaves).
float detailHeight(const OctaveSet& o, const Shape& s, float rough, float mtn, int kEnd, float texelM = 0.0f);
vec2 craterHeight(const OctaveSet& o, const Shape& s, int kStart, int kEnd, float texelM = 0.0f);
float duneHeight(const OctaveSet& o, const Shape& s, int kStart, int kEnd, float sandiness);
// Raw noise for CPU generators: octave k noise at the point.
float noiseAt(const OctaveSet& o, int k, uint32_t seed);
vec4 noiseDAt(const OctaveSet& o, int k, uint32_t seed);
vec2 craterAt(const OctaveSet& o, int k, uint32_t seed, float density);
vec2 cellularAt(const OctaveSet& o, int k, uint32_t seed);

} // namespace sh
