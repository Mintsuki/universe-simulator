// Compiles the GLSL shared noise/terrain code as C++ (see shaders/common).
#include "planet/shared.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace sh {
namespace glsl {
using namespace glm;
using uint = unsigned int;

thread_local const OctaveSet* tlOct = nullptr;

#include "common/snoise.glsl"
#include "common/terrain_shared.glsl"

OctPt octavePoint(int k) {
    OctPt o;
    o.base = tlOct->base[k];
    o.p = tlOct->frac[k];
    o.up = tlOct->up[k % 3];
    return o;
}
} // namespace glsl

static mat3 makeRot(double ax, double ay, double az, double ang) {
    return mat3(glm::mat3_cast(glm::angleAxis(ang, glm::normalize(dvec3(ax, ay, az)))));
}

const mat3& octaveRotation(int i) {
    static const mat3 R[3] = {
        mat3(1.0f),
        makeRot(0.36, 0.48, 0.8, 0.9),
        makeRot(-0.6, 0.2, 0.77, 1.7),
    };
    return R[i];
}

void computeOctaves(const dvec3& dir, OctaveSet& out) {
    dmat3 R[3] = {dmat3(octaveRotation(0)), dmat3(octaveRotation(1)), dmat3(octaveRotation(2))};
    dvec3 rd[3] = {R[0] * dir, R[1] * dir, R[2] * dir};
    for (int i = 0; i < 3; i++) out.up[i] = vec3(glm::normalize(rd[i]));
    double s = 1.0;
    for (int k = 0; k < NOCT; k++) {
        dvec3 q = rd[k % 3] * s;
        dvec3 fl = glm::floor(q);
        dvec3 m = fl - glm::floor(fl / 289.0) * 289.0;
        out.base[k] = vec3(m);
        out.frac[k] = vec3(q - fl);
        s *= 2.0;
    }
}

static glsl::PlanetShape conv(const Shape& s) {
    glsl::PlanetShape p;
    p.radius = s.radius;
    p.mountainHeight = s.mountainHeight;
    p.craterDensity = s.craterDensity;
    p.volcanism = s.volcanism;
    p.seed = (float)(s.seed % 289u);
    p.type = s.type;
    p.kMacro = s.kMacro;
    p.hills = s.hills;
    p.plateaus = s.plateaus;
    p.terraces = s.terraces;
    p.volcanoes = s.volcanoes;
    static const int dbg = getenv("GEO_DEBUG") ? atoi(getenv("GEO_DEBUG")) : 0;
    p.debugOff = dbg;
    return p;
}

vec4 surfaceRelief(const OctaveSet& o, const Shape& s, float elev, float rough, float moist, float sand, int kEnd,
                   float texelM, vec2 valley, float flat, float karst, float riverland) {
    glsl::tlOct = &o;
    return glsl::surfaceRelief(conv(s), elev, rough, moist, sand, kEnd, texelM, valley, flat, karst, riverland);
}

static glsl::RiverHit toG(const RiverHit& h) {
    glsl::RiverHit g;
    g.a = h.a;
    g.b = h.b;
    g.c = h.c;
    g.d = h.d;
    return g;
}
RiverHit riverNearest(const RiverHit& best, vec3 q, vec3 up, vec4 a, vec4 b, vec4 lv, vec4 ex, float radius, float bandScale) {
    glsl::RiverHit g = glsl::riverNearest(toG(best), q, up, a, b, lv, ex, radius, bandScale);
    RiverHit r;
    r.a = g.a;
    r.b = g.b;
    r.c = g.c;
    r.d = g.d;
    return r;
}
vec2 riverValley(const RiverHit& best) { return glsl::riverValley(toG(best)); }
vec4 riverCarve(float h, float water, float macroElev, const RiverHit& best, float plateauFrac, bool liquid, float pond,
                float texelM) {
    return glsl::riverCarve(h, water, macroElev, toG(best), plateauFrac, liquid, pond, texelM);
}
vec2 lakeShore(const OctaveSet& o, const Shape& s, float h, float water, float mask, float level) {
    glsl::tlOct = &o;
    return glsl::lakeShore(conv(s), h, water, mask, level);
}
float riverBandScale(const OctaveSet& o, const Shape& s) {
    glsl::tlOct = &o;
    return glsl::riverBandScale(conv(s));
}
float pondMask(const OctaveSet& o, const Shape& s, float texelM) {
    glsl::tlOct = &o;
    return glsl::pondMask(conv(s), texelM);
}

int craterStart(const Shape& s) { return glsl::craterStart(conv(s)); }

vec2 craterHeight(const OctaveSet& o, const Shape& s, int kStart, int kEnd, float texelM) {
    glsl::tlOct = &o;
    return glsl::craterHeight(conv(s), kStart, kEnd, texelM);
}

float duneHeight(const OctaveSet& o, const Shape& s, int kStart, int kEnd, float sandiness) {
    glsl::tlOct = &o;
    return glsl::duneHeight(conv(s), kStart, kEnd, sandiness);
}

static float seedf(uint32_t s) { return (float)(s % 289u); }
float noiseAt(const OctaveSet& o, int k, uint32_t seed) { return glsl::gnoise(o.base[k], o.frac[k], seedf(seed)); }
vec4 noiseDAt(const OctaveSet& o, int k, uint32_t seed) { return glsl::gnoised(o.base[k], o.frac[k], seedf(seed)); }
vec2 craterAt(const OctaveSet& o, int k, uint32_t seed, float density) { return glsl::craterLayer(o.base[k], o.frac[k], seedf(seed), density); }
vec2 cellularAt(const OctaveSet& o, int k, uint32_t seed) { return glsl::cellular(o.base[k], o.frac[k], seedf(seed)); }

} // namespace sh
