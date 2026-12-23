#include "planet/macro.h"
#include "core/rng.h"
#include "core/jobs.h"
#include "core/log.h"
#include "universe/names.h"
#include <array>
#include <map>
#include <queue>
#include <algorithm>
#include <chrono>
#include <unordered_set>
#include <cstdlib>
#include <string>

using namespace units;

int planetMaxOctave(double radius) { return std::clamp((int)std::floor(std::log2(radius / 1.2)), 8, sh::NOCT - 1); }

sh::Shape planetShape(const Body& b, int kMacro) {
    sh::Shape s;
    s.radius = (float)b.radius;
    s.mountainHeight = b.surf.mountainHeight;
    s.craterDensity = b.surf.craterDensity;
    s.volcanism = b.surf.volcanism;
    s.seed = b.surf.seed;
    s.type = surfaceType(b.type);
    s.kMacro = kMacro;
    s.hills = b.surf.hills;
    s.plateaus = b.surf.plateaus;
    s.terraces = b.surf.terraces;
    s.volcanoes = b.surf.volcanoes;
    return s;
}

namespace {

float fbmO(const sh::OctaveSet& o, int k0, int k1, uint32_t seed, float gain = 0.5f) {
    float s = 0, a = 1, n = 0;
    for (int k = k0; k <= k1; k++) {
        s += a * sh::noiseAt(o, k, seed + (uint32_t)k * 101u);
        n += a;
        a *= gain;
    }
    return s / n * 1.8f;
}

float ridgedO(const sh::OctaveSet& o, int k0, int k1, uint32_t seed) {
    float s = 0, a = 1, n = 0, w = 1;
    for (int k = k0; k <= k1; k++) {
        float v = 1.0f - std::abs(sh::noiseAt(o, k, seed + (uint32_t)k * 131u)) * 1.6f;
        v = std::max(v, 0.0f);
        v *= v;
        s += a * v * w;
        w = std::clamp(v * 1.5f, 0.0f, 1.0f);
        n += a;
        a *= 0.5f;
    }
    return s / n;
}

struct Fields {
    float h = 0, rough = 0.2f, mtn = 0, extra = 0, e = 0, mtnH = 0, rift = 0, hills = 0;
};

struct Generator {
    const Body& b;
    int N;
    uint32_t seed;
    sh::Shape shape;
    struct Plate {
        dvec3 c, omega;
        float cont;
    };
    std::vector<Plate> plates;
    struct Volcano {
        dvec3 c;
        double r, h;
    };
    std::vector<Volcano> volcanoes;
    // Small bodies: great craters that took a bite out of the whole, and the size of it all.
    struct Bite {
        dvec3 c;
        double r, depth;
    };
    std::vector<Bite> bites;
    double unit = 1.0;

    // Distance of the surface from the centre, in mean radii, before any relief.
    double lump(const dvec3& d) const {
        dvec3 ax(b.shapeAxes);
        double rr;
        if (b.lobe > 0) {
            // Two balls touching, seen from where they do.
            double r1 = 1.0, r2 = b.lobe, best = 0;
            dvec3 e = d / dvec3(1.0, ax.y, ax.z);
            double el = glm::length(e);
            e /= el;
            double t[2];
            for (int k = 0; k < 2; k++) {
                double rad = k ? r2 : r1, L = 0.86 * rad * (k ? -1.0 : 1.0), c = e.x * L;
                t[k] = c + std::sqrt(std::max(c * c - L * L + rad * rad, 0.0));
            }
            // (Rounded a little where they meet.)
            double k = 0.10, h = std::max(k - std::abs(t[0] - t[1]), 0.0) / k;
            best = std::max(t[0], t[1]) + h * h * k * 0.25;
            rr = best / el;
        } else {
            dvec3 e = d / ax;
            rr = 1.0 / glm::length(e);
        }
        return rr;
    }

    Generator(const Body& body, int n, int kMacro) : b(body), N(n), seed(body.surf.seed) {
        shape = planetShape(body, kMacro);
        Rng r(hashCombine(seed, 0xB1A7E5));
        int K = std::max(body.surf.plates, 4);
        for (int i = 0; i < K; i++) {
            Plate p;
            p.c = glm::normalize(dvec3(r.normal(), r.normal(), r.normal()));
            p.omega = glm::normalize(dvec3(r.normal(), r.normal(), r.normal())) * r.range(0.4, 1.4);
            p.cont = r.chance(0.42) ? (float)r.range(0.5, 1.0) : (float)r.range(-1.0, -0.4);
            plates.push_back(p);
        }
        int nv = 0;
        switch (b.type) {
        case BodyType::Desert: nv = r.irange(0, 4); break;
        case BodyType::Venusian: nv = r.irange(3, 10); break;
        case BodyType::Volcanic: nv = r.irange(6, 14); break;
        case BodyType::Terrestrial:
        case BodyType::Ocean: nv = r.irange(0, 3); break;
        default: break;
        }
        if (b.small) {
            int n = r.irange(2, 7);
            for (int i = 0; i < n; i++) {
                double w = r.logUniform(0.18, 0.75) * (0.35 + 0.65 * b.lumpy);
                bites.push_back({glm::normalize(dvec3(r.normal(), r.normal(), r.normal())), w, w * r.range(0.16, 0.30) * (0.3 + 0.7 * b.lumpy)});
            }
            double sum = 0;
            for (int i = 0; i < 600; i++) {
                double z = 1.0 - 2.0 * (i + 0.5) / 600, a = i * 2.399963, c = std::sqrt(1.0 - z * z);
                sum += std::pow(lump(dvec3(c * std::cos(a), c * std::sin(a), z)), 3.0) / 600;
            }
            unit = 1.0 / std::cbrt(sum);
        }
        for (int i = 0; i < nv; i++) {
            Volcano v;
            v.c = glm::normalize(dvec3(r.normal(), r.normal(), r.normal()));
            v.r = r.range(0.02, 0.09);
            v.h = r.range(0.4, 1.0) * b.surf.mountainHeight * (b.type == BodyType::Desert ? 2.5 : 1.2);
            volcanoes.push_back(v);
        }
    }

    float volcanoHeight(const dvec3& dir, float* caldera) const {
        float h = 0;
        for (auto& v : volcanoes) {
            double ang = std::acos(std::clamp(glm::dot(dir, v.c), -1.0, 1.0));
            if (ang > v.r * 3) continue;
            double x = ang / v.r;
            double cone = std::exp(-std::pow(x, 1.5) * 1.6);
            double cal = 1.0 - smoothstepd(0.08, 0.16, x);
            h += (float)(v.h * (cone - 0.12 * cal));
            if (caldera) *caldera = std::max(*caldera, (float)cal);
        }
        return h;
    }

    // Plate boundary analysis at a (lightly warped) direction.
    void plateInfo(const dvec3& d, float& bias, float& conv, float& edge) const {
        int i1 = 0, i2 = 1;
        double d1 = 1e9, d2 = 1e9;
        for (size_t i = 0; i < plates.size(); i++) {
            double a = std::acos(std::clamp(glm::dot(d, plates[i].c), -1.0, 1.0));
            if (a < d1) {
                d2 = d1;
                i2 = i1;
                d1 = a;
                i1 = (int)i;
            } else if (a < d2) {
                d2 = a;
                i2 = (int)i;
            }
        }
        const Plate &p1 = plates[i1], &p2 = plates[i2];
        double t = std::clamp(0.5 + (d2 - d1) / 0.12, 0.0, 1.0);
        bias = (float)lerpd(p2.cont, p1.cont, t);
        dvec3 sep = p2.c - p1.c;
        sep -= d * glm::dot(sep, d);
        dvec3 n = glm::length(sep) > 1e-9 ? glm::normalize(sep) : dvec3(0);
        dvec3 v1 = glm::cross(p1.omega, d), v2 = glm::cross(p2.omega, d);
        conv = (float)glm::dot(v1 - v2, n);
        double ed = (d2 - d1) * 0.5;
        edge = (float)std::exp(-(ed / 0.03) * (ed / 0.03));
        // Continental collisions raise the highest ranges.
        if (p1.cont > 0 && p2.cont > 0) conv *= 1.4f;
    }

    // The plate at a point of the ground, and what its nearest boundary does there (-1..1).
    int plateAt(const dvec3& dir, float& boundary) const {
        sh::OctaveSet o;
        sh::computeOctaves(dir, o);
        dvec3 w(fbmO(o, 1, 3, seed + 11), fbmO(o, 1, 3, seed + 12), fbmO(o, 1, 3, seed + 13)), d = glm::normalize(dir + w * 0.1);
        float bias, conv, edge;
        plateInfo(d, bias, conv, edge);
        boundary = std::clamp(conv * 1.2f, -1.0f, 1.0f) * edge;
        int best = 0;
        for (size_t i = 1; i < plates.size(); i++)
            if (glm::dot(d, plates[i].c) > glm::dot(d, plates[best].c)) best = (int)i;
        return best;
    }

    Fields sample(const dvec3& dir) const {
        Fields f;
        sh::OctaveSet o, ow;
        sh::computeOctaves(dir, o);
        dvec3 w(fbmO(o, 1, 3, seed + 11), fbmO(o, 1, 3, seed + 12), fbmO(o, 1, 3, seed + 13));
        dvec3 dw = glm::normalize(dir + w * 0.17);
        sh::computeOctaves(dw, ow);
        const SurfaceParams& s = b.surf;
        float MH = s.mountainHeight;
        switch (b.type) {
        case BodyType::Terrestrial:
        case BodyType::Ocean: {
            float c = fbmO(ow, 1, 6, seed + 20, 0.55f) * s.continentScale;
            float bias, conv, edge;
            plateInfo(glm::normalize(dir + w * 0.1), bias, conv, edge);
            f.e = c + bias * 0.22f;
            float along = 0.6f + 0.8f * std::max(fbmO(o, 3, 5, seed + 31), -0.5f);
            float mtnF = std::clamp(conv * 1.2f, 0.0f, 1.0f) * edge * along;
            f.rift = std::clamp(-conv * 1.2f, 0.0f, 1.0f) * edge;
            float rr = ridgedO(o, 4, 6, seed + 40);
            f.mtnH = MH * mtnF * (0.35f + 0.9f * rr) + MH * 0.22f * rr * rr * std::max(fbmO(o, 2, 3, seed + 41), 0.0f) * 2.0f;
            f.hills = fbmO(o, 4, 6, seed + 50) * 350.0f;
            f.rough = std::clamp(0.12f + mtnF * 1.1f + rr * 0.25f + std::max(fbmO(o, 2, 4, seed + 52), 0.0f) * 0.6f, 0.0f, 1.0f);
            f.mtn = std::clamp(mtnF * 1.4f + rr * 0.3f, 0.0f, 1.0f);
            break;
        }
        case BodyType::Desert: {
            float c = fbmO(ow, 1, 5, seed + 20, 0.55f);
            float cal = 0;
            float rift = 1.0f - smoothstepd(0.0, 0.035, std::abs(fbmO(ow, 2, 3, seed + 44)));
            float region = (float)smoothstepd(0.1, 0.4, fbmO(o, 1, 2, seed + 45));
            f.h = c * 3500.0f + volcanoHeight(dir, &cal) - rift * region * 4500.0f + fbmO(o, 4, 6, seed + 50) * 500.0f;
            f.rough = std::clamp(0.3f + ridgedO(o, 3, 5, seed + 40) * 0.5f + rift * region, 0.0f, 1.0f);
            f.mtn = 0.3f;
            f.extra = (float)smoothstepd(0.1, 0.5, fbmO(o, 2, 4, seed + 60)); // sand seas
            break;
        }
        case BodyType::Ice: {
            f.h = fbmO(ow, 1, 5, seed + 20) * 900.0f;
            float crack = 1.0f - (float)smoothstepd(0.0, 0.05, std::abs(fbmO(ow, 2, 4, seed + 70)));
            f.extra = crack;
            f.h += crack * 150.0f;
            f.rough = 0.25f;
            f.mtn = 0.5f;
            break;
        }
        case BodyType::Asteroid:
        case BodyType::Comet: {
            double rr = lump(dir) * unit, odd = b.lumpy;
            rr *= 1.0 + odd * (fbmO(ow, 1, 3, seed + 20) * 0.24 + ridgedO(o, 2, 5, seed + 21) * 0.05 - 0.02) + fbmO(o, 3, 6, seed + 22) * (0.012 + 0.03 * odd);
            for (const Bite& q : bites) {
                double x = std::acos(std::clamp(glm::dot(dir, q.c), -1.0, 1.0)) / (q.r * (1.0 + 0.25 * fbmO(o, 2, 4, seed + 23)));
                if (x < 2.2) rr += q.depth * (x < 1.0 ? -(1.0 - x * x) + 0.22 * x * x : 0.22 * std::exp(-(x - 1.0) * 4.0));
            }
            f.h = (float)(b.radius * (rr - 1.0));
            f.extra = 0.5f * (float)smoothstepd(0.05, 0.35, fbmO(o, 1, 4, seed + 24));
            f.rough = b.type == BodyType::Comet ? 0.55f : 0.35f;
            f.mtn = b.type == BodyType::Comet ? 0.6f : 0.35f;
            break;
        }
        case BodyType::Barren: {
            f.h = fbmO(ow, 1, 4, seed + 20) * 2500.0f;
            float m = (float)smoothstepd(-0.05, -0.35, fbmO(ow, 1, 3, seed + 77));
            f.h = glm::mix(f.h, -1800.0f + fbmO(o, 4, 6, seed + 78) * 80.0f, m);
            f.extra = m;
            f.rough = 0.45f * (1.0f - m) + 0.1f;
            f.mtn = 0.4f;
            break;
        }
        case BodyType::Volcanic: {
            float cal = 0;
            f.h = fbmO(ow, 1, 5, seed + 20) * 1200.0f + volcanoHeight(dir, &cal) * 0.4f;
            vec2 cell = sh::cellularAt(o, 4, seed + 90);
            float patera = 1.0f - (float)smoothstepd(0.0, 0.25, cell.x);
            f.h -= patera * 400.0f;
            float massif = (float)smoothstepd(0.55, 0.8, ridgedO(o, 2, 4, seed + 91));
            f.h += massif * MH * 0.8f;
            f.extra = std::max(patera, cal);
            f.rough = 0.2f + massif * 0.6f;
            f.mtn = massif;
            break;
        }
        case BodyType::Lava: {
            f.h = fbmO(ow, 1, 5, seed + 20) * 1800.0f + fbmO(o, 4, 6, seed + 50) * 300.0f;
            f.rough = 0.3f;
            f.mtn = 0.2f;
            break;
        }
        case BodyType::Venusian: {
            float cal = 0;
            float c = fbmO(ow, 1, 5, seed + 20);
            float tess = (float)smoothstepd(0.2, 0.5, c) * ridgedO(o, 3, 6, seed + 40);
            f.h = c * 1500.0f + tess * 2500.0f + volcanoHeight(dir, &cal);
            f.rough = 0.15f + tess;
            f.mtn = tess;
            f.extra = cal;
            break;
        }
        case BodyType::Titan: {
            f.h = fbmO(ow, 1, 5, seed + 20) * 700.0f - 450.0f * (float)std::pow(std::abs(dir.z), 3.0) +
                  fbmO(o, 4, 6, seed + 50) * 150.0f;
            f.extra = (1.0f - (float)smoothstepd(0.25, 0.5, std::abs(dir.z))) * (float)smoothstepd(-0.2, 0.3, fbmO(o, 2, 4, seed + 60));
            f.rough = 0.2f;
            f.mtn = 0.2f;
            break;
        }
        default: break;
        }
        if (s.craterDensity > 0.0f) f.h += sh::craterHeight(o, shape, 3, sh::craterStart(shape), 0.0f).x;
        return f;
    }
};

// Cube-map cell helpers for hydrology (interior cells only).
struct Grid {
    int N;
    explicit Grid(int n) : N(n) {}
    int count() const { return 6 * N * N; }
    int id(int f, int x, int y) const { return (f * N + y) * N + x; }
    dvec3 dir(int f, double x, double y) const { return cubeToSphere(f, -1.0 + (x + 0.5) * 2.0 / N, -1.0 + (y + 0.5) * 2.0 / N); }
    int locate(const dvec3& d) const {
        int f;
        double a, b;
        sphereToCube(d, f, a, b);
        int x = std::clamp((int)std::floor((a + 1.0) * 0.5 * N), 0, N - 1);
        int y = std::clamp((int)std::floor((b + 1.0) * 0.5 * N), 0, N - 1);
        return id(f, x, y);
    }
};

} // namespace

void PlanetMacro::sample(const dvec3& dir, vec4& o0, vec4& o1) const {
    vec4 o2;
    sample(dir, o0, o1, o2);
}

void PlanetMacro::sample(const dvec3& dir, vec4& o0, vec4& o1, vec4& o2) const {
    dvec4 s0(0), s1(0), s2(0);
    const bool has2 = !d2.empty();
    // Adds one face's maps at (a, b), times w0.
    auto add = [&](int f, double a, double b, double w0) {
        double x = (a + 1.0) * 0.5 * N - 0.5, y = (b + 1.0) * 0.5 * N - 0.5;
        int ix = (int)std::floor(x), iy = (int)std::floor(y);
        auto bspline = [](double t, double w[4]) {
            double t2 = t * t, t3 = t2 * t;
            w[0] = (1 - 3 * t + 3 * t2 - t3) / 6.0;
            w[1] = (4 - 6 * t2 + 3 * t3) / 6.0;
            w[2] = (1 + 3 * t + 3 * t2 - 3 * t3) / 6.0;
            w[3] = t3 / 6.0;
        };
        double wx[4], wy[4];
        bspline(x - ix, wx);
        bspline(y - iy, wy);
        for (int j = 0; j < 4; j++)
            for (int i = 0; i < 4; i++) {
                int xx = std::clamp(ix - 1 + i, -PAD, N + PAD - 1), yy = std::clamp(iy - 1 + j, -PAD, N + PAD - 1);
                size_t k = idx(f, xx, yy) * 4;
                double w = wx[i] * wy[j] * w0;
                s0 += w * dvec4(d0[k], d0[k + 1], d0[k + 2], d0[k + 3]);
                s1 += w * dvec4(d1[k], d1[k + 1], d1[k + 2], d1[k + 3]);
                if (has2) s2 += w * dvec4(d2[k], d2[k + 1], d2[k + 2], d2[k + 3]);
            }
    };
    // Near the edges of the cube its faces blend (see macroSample in terrain_gen.comp).
    int f0;
    double a0, b0;
    sphereToCube(dir, f0, a0, b0);
    const double m = 3.0 / N;
    auto in = [&](double v) { return smoothstepd(-m, m, 1.0 - std::abs(v)); };
    double all = in(a0) * in(b0);
    add(f0, a0, b0, all);
    if (all < 1.0) {
        for (int f = 0; f < 6; f++) {
            const CubeFace& cf = cubeFace(f);
            double c = glm::dot(dir, cf.n);
            if (f == f0 || c < 0.3) continue;
            double a = std::atan(glm::dot(dir, cf.t) / c) * 4.0 / units::PI, b = std::atan(glm::dot(dir, cf.b) / c) * 4.0 / units::PI;
            double w = in(a) * in(b);
            if (w <= 0.0) continue;
            add(f, a, b, w);
            all += w;
        }
        s0 /= all;
        s1 /= all;
        s2 /= all;
    }
    o0 = vec4(s0);
    o1 = vec4(s1);
    o2 = vec4(s2);
}

double PlanetMacro::height(const dvec3& dir, double* water, float texelM, int kLimit, bool withRivers, float* surfClass) const {
    vec4 m0, m1, m2;
    sample(dir, m0, m1, m2);
    sh::OctaveSet o;
    sh::computeOctaves(dir, o);
    int kEnd = planetMaxOctave(shape.radius) + 1;
    if (texelM > 0) kEnd = std::clamp(std::min(kEnd, (int)std::floor(std::log2(shape.radius / (2.0 * texelM))) + 1), kMacro, sh::NOCT);
    kEnd = std::min(kEnd, kLimit);

    // The nearest river channel, from the same segments the GPU chunks get.
    sh::RiverHit river;
    if (withRivers && hydrology && !rivers.empty()) {
        std::lock_guard<std::mutex> lock(riverCacheMutex);
        int face;
        double a, b;
        sphereToCube(dir, face, a, b);
        double cell = 1000.0 / shape.radius; // reuse the list within ~1 km
        if (face != riverCacheFace || std::abs(a - riverCacheA) > cell || std::abs(b - riverCacheB) > cell || texelM != riverCacheTexel) {
            double span = 12000.0 / shape.radius;
            riverCacheFace = face;
            riverCacheA = a;
            riverCacheB = b;
            riverCacheRef = cubeToSphere(face, a, b);
            riverCacheTexel = texelM;
            // Subdivided like the finest chunks, which are what the camera stands on.
            // Width cut-off and meander subdivision as in a chunk of this texel size
            // (the finest chunks, which the camera stands on, when texelM is 0).
            double chunkM = texelM > 0.0f ? 64.0 * texelM * 1.41 : 25.0;
            chunkRivers(face, a - span, a + span, b - span, b + span, texelM, riverCacheRef, shape.radius, riverCache, chunkM);
        }
        vec3 q = vec3(dir - riverCacheRef);
        float bandScale = sh::riverBandScale(o, shape);
        for (const GpuRiverSeg& s : riverCache) river = sh::riverNearest(river, q, vec3(dir), s.a, s.b, s.lv, s.ex, shape.radius, bandScale);
    }
    vec2 valley = sh::riverValley(river);

    float sand = (shape.type == 5 || shape.type == 11) ? std::clamp(m1.w * 1.5f - 0.2f, 0.0f, 1.0f) : 0.0f;
    float flat = (float)smoothstepd(0.3, 0.7, m2.x);
    vec4 rel = sh::surfaceRelief(o, shape, m0.x, m1.z, m1.y, sand, kEnd, texelM, valley, flat, m2.z, m2.w);
    float h = m0.x + rel.x;
    if (shape.craterDensity > 0) h += sh::craterHeight(o, shape, sh::craterStart(shape), kEnd, texelM).x;
    float w = hasSea ? 0.0f : -1e6f;
    vec2 lake = sh::lakeShore(o, shape, h, w, m0.z, m0.w);
    h = lake.x;
    w = lake.y;
    vec4 carved = sh::riverCarve(h, w, m0.x, river, rel.w, hasSea, sh::pondMask(o, shape, texelM), texelM);
    if (water) *water = carved.y > -1e5f ? carved.y : -1e9;
    if (surfClass) *surfClass = std::clamp(m2.x - m2.y + carved.w, -1.0f, 1.0f);
    return carved.x;
}

std::string PlanetMacro::explain(const dvec3& dir) const {
    vec4 m0, m1, m2;
    sample(dir, m0, m1, m2);
    double w, h = height(dir, &w), plain = height(dir, nullptr, 0.0f, 99, false);
    sh::RiverHit river;
    {
        std::lock_guard<std::mutex> lock(riverCacheMutex);
        sh::OctaveSet o;
        sh::computeOctaves(dir, o);
        float bandScale = sh::riverBandScale(o, shape);
        for (const GpuRiverSeg& s : riverCache) river = sh::riverNearest(river, vec3(dir - riverCacheRef), vec3(dir), s.a, s.b, s.lv, s.ex, shape.radius, bandScale);
    }
    vec2 v = sh::riverValley(river);
    char buf[512];
    snprintf(buf, sizeof buf,
             "height %.2f water %.2f | without rivers %.2f | macro %.2f lake %.3f level %.1f rough %.3f riverland %.3f marsh %.3f salt %.3f karst %.3f | river: %.1f m off, width %.1f level %.2f kind "
             "%.0f band %.0f, plain %.2f weight %.3f front %.3f subdued %.3f | valley %.3f %.3f",
             h, w, plain, m0.x, m0.z, m0.w, m1.z, m2.w, m2.y, m2.x, m2.z, river.a.y, river.a.z, river.a.w, river.b.w, river.b.z, river.c.x, river.c.y, river.d.x, river.d.y, v.x, v.y);
    return buf;
}

// Smooth random curve through a value at every whole number, about -1..1.
static double wander(double x, uint32_t seed) {
    double f = std::floor(x), t = x - f;
    auto at = [&](double i) { return (double)(hashCombine(seed, (uint64_t)(int64_t)i) >> 11) * 0x1.0p-52 - 1.0; };
    return lerpd(at(f), at(f + 1.0), t * t * (3.0 - 2.0 * t));
}

// The bends of a river between two nodes, from the way it heads: each bend turns off the
// valley's line and back again, one gently, the next so far that it doubles back, with
// lengths, skews and shapes of their own. Straight and winding reaches take turns.
struct RiverBends {
    // At even steps along the channel (0..1): how far along the valley (0..1), and off its
    // line (m, to the side of cross(up, along)); how far along at most so far (levels only
    // fall); how sharply it bends there (0..1).
    std::vector<float> along, off, down, sharp;
    float far = 0.0f;
    RiverBends(const RiverSeg& r, double length) {
        const int STEPS = 16, n = std::max(r.halfWaves, 1), M = n * STEPS;
        Rng g(hashCombine(r.seed, 0xbe7dull));
        std::vector<double> x(M + 1, 0.0), y(M + 1, 0.0);
        sharp.assign(M + 1, 0.0f);
        double side = r.side;
        // (A few bends alone have no room to double back, nor have the arms of a delta.)
        const double mostTurn = r.kind == RIVER_DELTA || r.kind == RIVER_WETLAND ? 0.7 : n < 4 ? 0.9 : 1.95;
        for (int i = 0; i < n; i++, side = -side) {
            double u = lerpd(r.u0, r.u1, (i + 0.5) / n); // place along the river, in widths
            double reach = std::clamp(0.5 + 0.75 * wander(u / 75.0, 0x51u) + 0.35 * wander(u / 210.0, 0x52u), 0.0, 1.0);
            double turn = std::clamp(r.winding * lerpd(0.25, 1.9, reach) * std::exp(g.range(-0.5, 0.4)), 0.1, mostTurn);
            // (Bends that hardly turn are long and shallow, tight ones shorter.)
            double len = std::exp(g.range(-0.65, 0.65)) * lerpd(1.35, 0.95, std::min(turn / 1.5, 1.0));
            double skew = std::exp(g.range(-0.4, 0.25)), twin = g.range(-0.1, 0.24) * std::min(turn, 1.0);
            double drift = 0.0;
            for (int k = 1; k <= STEPS; k++) {
                double v = std::pow((k - 0.5) / STEPS, skew), way = i * STEPS + k - 0.5;
                // (The whole belt swings a little, too, but leaves and arrives in line.)
                drift = 0.35 * wander(u / 40.0 + (way / M - (i + 0.5) / n) * (r.u1 - r.u0) / 40.0, 0x53u) * std::sin(units::PI * way / M);
                double heading = std::clamp(side * turn * (std::sin(units::PI * v) + twin * std::sin(3.0 * units::PI * v)) + drift, -2.05, 2.05);
                int j = i * STEPS + k;
                x[j] = x[j - 1] + std::cos(heading) * len / STEPS;
                y[j] = y[j - 1] + std::sin(heading) * len / STEPS;
                sharp[j] = (float)std::min(std::abs(std::sin(units::PI * v)) * turn / 1.4, 1.0);
            }
        }
        // Fitted between the nodes: scaled to the length, and turned to end on the line.
        double X = std::max(x[M], 1e-6), Y = y[M], scale = length / X;
        along.resize(M + 1);
        off.resize(M + 1);
        down.resize(M + 1);
        float most = 0.0f;
        for (int j = 0; j <= M; j++) {
            along[j] = (float)(x[j] / X);
            off[j] = (float)((y[j] - Y * std::clamp(x[j] / X, 0.0, 1.0)) * scale);
            most = std::max(most, std::clamp(along[j], 0.0f, 1.0f));
            down[j] = most;
            far = std::max(far, std::abs(off[j]));
        }
        along[M] = down[M] = 1.0f;
        off[M] = 0.0f;
    }
    float at(const std::vector<float>& v, double q) const {
        double p = std::clamp(q, 0.0, 1.0) * (v.size() - 1);
        size_t k = std::min((size_t)p, v.size() - 2);
        return (float)lerpd(v[k], v[k + 1], p - k);
    }
};

void PlanetMacro::chunkRivers(int face, double a0, double a1, double b0, double b1, double texelM, const dvec3& c,
                              double radius, std::vector<GpuRiverSeg>& out, double subdivChunk) const {
    out.clear();
    if (rivers.empty()) return;
    const double lo = -1.2, hi = 1.2;
    double margin = (2500.0 + 0.0) / radius * 1.3; // face units ~ radians near the centre
    auto toBin = [&](double v) { return std::clamp((int)std::floor((v - lo) / (hi - lo) * NB), 0, NB - 1); };
    int x0 = toBin(a0 - margin), x1 = toBin(a1 + margin), y0 = toBin(b0 - margin), y1 = toBin(b1 + margin);
    std::vector<uint32_t> cand;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            for (uint32_t s : bins[(size_t)face * NB * NB + y * NB + x]) cand.push_back(s);
    std::sort(cand.begin(), cand.end());
    cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
    // Chunk bounds as a cap: centre c, angular radius.
    dvec3 corner = cubeToSphere(face, a0, b0);
    double capR = std::acos(std::clamp(glm::dot(corner, c), -1.0, 1.0)) * 1.05;
    // Everything a channel influences: its valley (half width + max(4w, 400 m))
    // and its banks (up to 1.5 km), so neighbouring chunks agree. Delta and
    // wetland bands reach 1.5 bands (times the shoreline noise) and their
    // submerged front ~2 km more; sinkholes their radius.
    auto reachOf = [&](const RiverSeg& r) {
        double bandMax = std::max(r.band0, r.band1);
        return (std::max(r.w0, r.w1) * 5.0 + 1600.0 + (bandMax > 0.0 ? 1.8 * bandMax + 2600.0 : 0.0) + r.sink * 1.2) / radius;
        // (1.8 bands + 2.6 km covers the plain, its front and the subdued relief, 1.5 bands + 300 m.)
    };
    // Drop rivers too thin to be resolved by this chunk, and those out of reach
    // (before capping the count, so neighbouring chunks keep the same ones).
    double minW = texelM * 0.35;
    std::vector<uint32_t> keep;
    for (uint32_t s : cand) {
        const RiverSeg& r = rivers[s];
        // Delta plains, sinkholes and gorges matter even where their channels are too thin.
        if (!(std::max(r.w0, r.w1) >= minW || r.cut >= texelM * 0.3 || std::max(r.band0, r.band1) >= texelM * 1.5 || r.sink >= texelM * 2.0)) continue;
        double segLen = std::acos(std::clamp(glm::dot(r.p0, r.p1), -1.0, 1.0));
        dvec3 mid = glm::normalize(r.p0 + r.p1);
        double dm = std::acos(std::clamp(glm::dot(mid, c), -1.0, 1.0));
        if (dm > capR + segLen * 0.75 + reachOf(r)) continue;
        keep.push_back(s);
    }
    std::sort(keep.begin(), keep.end(), [&](uint32_t a, uint32_t b) { return rivers[a].w1 > rivers[b].w1; });
    if (keep.size() > 300) keep.resize(300);
    for (uint32_t si : keep) {
        const RiverSeg& r = rivers[si];
        double segLen = std::acos(std::clamp(glm::dot(r.p0, r.p1), -1.0, 1.0)) * radius;
        double reach = reachOf(r);
        double chunkSize = subdivChunk > 0.0 ? subdivChunk : (a1 - a0) * 0.25 * units::PI * radius * 1.41; // (the same for all chunks of a level)
        // Meanders: whole half-waves per segment (zero offset at both ends, so
        // tributaries meet the main river), across the local direction of the
        // path; faded out where this chunk cannot resolve them.
        double lambda = 2.0 * segLen / std::max(r.halfWaves, 1);
        double fade = texelM > 0.0 ? std::clamp((lambda / texelM - 4.0) / 6.0, 0.0, 1.0) : 1.0;
        int nsub = (int)std::clamp(std::max(segLen / std::max(chunkSize * 0.2, texelM * 3.0), fade > 0.0 ? r.halfWaves * 12.0 : 0.0), 1.0, 1200.0);
        std::unique_ptr<RiverBends> bends;
        if (fade > 0.0) bends = std::make_unique<RiverBends>(r, segLen);
        // (q: way along the channel, 0..1.)
        auto valleyAt = [&](double q) { return bends ? lerpd(q, bends->at(bends->down, q), fade) : q; };
        auto curve = [&](double q) {
            if (!bends) return glm::normalize(r.course(q));
            double t = lerpd(q, bends->at(bends->along, q), fade), t2 = t * t;
            dvec3 p = r.course(t);
            dvec3 tan = 0.5 * ((-r.prev + r.p1) + 2.0 * (2.0 * r.prev - 5.0 * r.p0 + 4.0 * r.p1 - r.next) * t +
                               3.0 * (-r.prev + 3.0 * r.p0 - 3.0 * r.p1 + r.next) * t2);
            dvec3 across = glm::normalize(glm::cross(p, tan) + dvec3(1e-12));
            return glm::normalize(p + across * (bends->at(bends->off, q) * fade / radius));
        };
        // Width varies along the river, irregularly and on many scales (continuous across
        // segments: keyed on the distance in channel widths): narrows, long wide reaches,
        // pools; a little more in the bends than between them.
        auto widthAt = [&](double q) {
            double w = lerpd(r.w0, r.w1, q), u = lerpd(r.u0, r.u1, q);
            double v = 0.3 * wander(u / 85.0, 0x61u) + 0.27 * wander(u / 23.0, 0x62u) + 0.2 * wander(u / 7.0, 0x63u) + 0.1 * wander(u / 2.3, 0x64u);
            if (bends) v += 0.2 * fade * (bends->at(bends->sharp, q) - 0.4);
            return (float)(w * std::exp(v));
        };
        dvec3 prevP = curve(0.0);
        for (int k = 1; k <= nsub; k++) {
            double t = (double)k / nsub;
            dvec3 p = curve(t);
            double t0 = (double)(k - 1) / nsub;
            dvec3 sm = glm::normalize(prevP + p);
            double ds = std::acos(std::clamp(glm::dot(sm, c), -1.0, 1.0));
            double half = std::acos(std::clamp(glm::dot(prevP, p), -1.0, 1.0)) * 0.5;
            if (ds < capR + half + reach) {
                GpuRiverSeg g;
                float wa = widthAt(t0), wb = widthAt(t);
                g.a = vec4(vec3(prevP - c), wa);
                g.b = vec4(vec3(p - c), wb);
                g.lv = vec4(r.levelAt(valleyAt(t0)), r.levelAt(valleyAt(t)), (float)lerpd(r.u0, r.u1, t0),
                            (float)lerpd(r.u0, r.u1, t));
                g.ex = vec4((float)lerpd(r.band0, r.band1, t0), (float)lerpd(r.band0, r.band1, t), (float)r.kind,
                            k == nsub ? r.sink : 0.0f);
                out.push_back(g);
                if (out.size() >= 6000) return;
            }
            prevP = p;
        }
    }
}

// Texel of the weather's cube maps at a direction, and where in it (GL cube map
// face selection, matching how the shaders sample it).
static int weatherTexel(const dvec3& d, double& x, double& y) {
    const int E = PlanetMacro::ELEV_N;
    dvec3 a = glm::abs(d);
    int face;
    double s, t, ma;
    if (a.x >= a.y && a.x >= a.z) { face = d.x > 0 ? 0 : 1; ma = a.x; s = d.x > 0 ? -d.z : d.z; t = -d.y; }
    else if (a.y >= a.z) { face = d.y > 0 ? 2 : 3; ma = a.y; s = d.x; t = d.y > 0 ? d.z : -d.z; }
    else { face = d.z > 0 ? 4 : 5; ma = a.z; s = d.z > 0 ? d.x : -d.x; t = -d.y; }
    x = std::clamp((s / ma * 0.5 + 0.5) * E - 0.5, 0.0, E - 1.001);
    y = std::clamp((t / ma * 0.5 + 0.5) * E - 0.5, 0.0, E - 1.001);
    return face;
}

template <class T> static T weatherLookup(const std::vector<T>& v, const dvec3& d) {
    const int E = PlanetMacro::ELEV_N;
    double x, y;
    int f = weatherTexel(d, x, y), xi = (int)x, yi = (int)y;
    float fx = (float)(x - xi), fy = (float)(y - yi);
    size_t i = ((size_t)f * E + yi) * E + xi;
    return (v[i] * (1.0f - fx) + v[i + 1] * fx) * (1.0f - fy) + (v[i + E] * (1.0f - fx) + v[i + E + 1] * fx) * fy;
}

float PlanetMacro::weatherGround(const dvec3& d) const { return elevCube.empty() ? 0.0f : weatherLookup(elevCube, d); }

vec2 PlanetMacro::sea(const dvec3& d) const { return seaCube.empty() ? vec2(0.0f, 15.0f) : weatherLookup(seaCube, d); }

vec4 PlanetMacro::relief(const dvec3& d) const { return reliefCube.empty() ? vec4(0.0f, 0.5f, 15.0f, 0.0f) : weatherLookup(reliefCube, d); }

const char* riverEndName(int e) {
    static const char* names[END_COUNT] = {"estuary", "delta", "birdsfoot", "cuspate", "tidal", "lakedelta",
                                           "saltlake", "saltpan", "inland", "dry", "sinkhole"};
    return e >= 0 && e < END_COUNT ? names[e] : "?";
}

// Fits the water levels of the rivers to the ground as rendered. The drainage map only
// knows one height per cell of some 30 km, which the smoothed map and the relief on it
// can undercut by a hundred metres: the river would stand above the land. Levels follow
// the lowest ground beside the river, always fall downstream, and never sink below the
// lake or sea ahead.
static void fitRiverLevels(PlanetMacro& m) {
    constexpr int K = RiverSeg::NLEV, SUB = 2;
    using Prof = std::array<float, K + 1>;
    const double R = m.shape.radius;
    const size_t n = m.rivers.size();
    if (!n) return;
    const float texel = 60.0f;
    const int kEnd = std::clamp((int)std::floor(std::log2(R / (2.0 * texel))) + 1, m.kMacro, sh::NOCT);
    // Ground (m) at a point of the valley, or without the river; standing water; macro elevation.
    auto ground = [&](const dvec3& d, vec2 valley, float& water, float& macro) {
        vec4 m0, m1, m2;
        m.sample(d, m0, m1, m2);
        sh::OctaveSet o;
        sh::computeOctaves(d, o);
        macro = m0.x;
        water = m.hasSea ? 0.0f : -1e6f;
        float h = m0.x + sh::surfaceRelief(o, m.shape, m0.x, m1.z, m1.y, 0.0f, kEnd, texel, valley, (float)smoothstepd(0.3, 0.7, m2.x), m2.z, m2.w).x;
        if (m.shape.craterDensity > 0) h += sh::craterHeight(o, m.shape, sh::craterStart(m.shape), kEnd, texel).x;
        vec2 lake = sh::lakeShore(o, m.shape, h, water, m0.z, m0.w);
        water = lake.y;
        return lake.x;
    };
    // Branches of deltas in the sea or a lake keep the levels they were built with.
    auto fits = [&](const RiverSeg& r) { return r.kind != RIVER_DELTA || r.band0 <= 0.0f; };
    std::vector<Prof> low(n), standing(n), full(n), lev(n);
    JobSystem::get().parallelFor((int)n, [&](int i) {
        const RiverSeg& r = m.rivers[i];
        if (!fits(r)) return;
        low[i].fill(1e30f);
        standing[i].fill(-1e30f);
        full[i].fill(0.0f);
        const bool dry = r.l0 < -1e5f; // no liquid on this world: beds follow the ground
        for (int q = 0; q <= K * SUB; q++) {
            double t = (double)q / (K * SUB), w = lerpd(r.w0, r.w1, t);
            dvec3 p = glm::normalize(r.course(t));
            dvec3 across = glm::normalize(glm::cross(p, r.course(std::min(t + 0.01, 1.0)) - r.course(std::max(t - 0.01, 0.0))) + dvec3(1e-15));
            float wl, mac, g = 1e30f;
            if (!dry)
                for (double off : {w * 0.5 + 10.0, w * 0.5 + r.meander * 0.5 + 40.0, w * 0.5 + r.meander + 60.0, w * 0.5 + r.meander + 500.0})
                    for (int side = -1; side <= 1; side += 2) {
                        vec2 valley(1.0f - (float)smoothstepd(0.0, std::max(w * 4.0, 400.0), off - w * 0.5), 1.0f - (float)smoothstepd(0.0, std::max(w * 4.0, 1200.0), off - w * 0.5));
                        // (Land a way off may lie a little lower: a natural levee.)
                        float h = ground(glm::normalize(p + across * (side * off / R)), valley, wl, mac);
                        g = std::min(g, std::max(h, wl) - 0.6f + 0.04f * (float)std::max(off - w * 0.5 - r.meander - 60.0, 0.0));
                    }
            float here = dry ? 0.0f : ground(p, vec2(1.0f), wl, mac);
            float st = !dry && here < wl ? wl : -1e30f;
            float all = ground(p, vec2(0.0f), wl, mac);
            if (dry) all -= mac - 3.0f;
            int k = q / SUB;
            for (int j : {k, q % SUB ? k + 1 : k}) {
                low[i][j] = std::min(low[i][j], g);
                standing[i][j] = std::max(standing[i][j], st);
                if (std::abs(all) > std::abs(full[i][j])) full[i][j] = all;
            }
        }
    });
    // How the reaches hang together.
    struct Node {
        std::vector<int> in, out;
        float floor = -1e30f, pin = 1e30f;
        int waiting = 0;
    };
    std::map<std::array<int64_t, 3>, int> at;
    std::vector<Node> nodes;
    auto node = [&](const dvec3& p) {
        auto [it, fresh] = at.try_emplace({std::llround(p.x * 1e8), std::llround(p.y * 1e8), std::llround(p.z * 1e8)}, (int)nodes.size());
        if (fresh) nodes.emplace_back();
        return it->second;
    };
    std::vector<std::pair<int, int>> ends(n, {-1, -1});
    for (size_t i = 0; i < n; i++) {
        const RiverSeg& r = m.rivers[i];
        if (r.l0 < -1e5f) continue;
        int a = node(r.p0);
        if (!fits(r)) {
            nodes[a].floor = std::max(nodes[a].floor, r.l0);
            nodes[a].pin = std::min(nodes[a].pin, r.l0);
            continue;
        }
        int b = node(r.p1);
        ends[i] = {a, b};
        nodes[a].out.push_back((int)i);
        nodes[b].in.push_back((int)i);
        nodes[b].waiting++;
    }
    std::vector<int> order;
    for (size_t j = 0; j < nodes.size(); j++)
        if (!nodes[j].waiting) order.push_back((int)j);
    for (size_t j = 0; j < order.size(); j++)
        for (int i : nodes[order[j]].out)
            if (--nodes[ends[i].second].waiting == 0) order.push_back(ends[i].second);
    // Upstream from the mouths: no lower than the water ahead.
    const float fall = 2e-5f; // at least (2 cm per km)
    auto step = [&](const RiverSeg& r) { return fall * (float)(std::acos(std::clamp(glm::dot(r.p0, r.p1), -1.0, 1.0)) * R / K); };
    std::vector<Prof> floors(n);
    for (size_t j = order.size(); j-- > 0;) {
        Node& nd = nodes[order[j]];
        for (int i : nd.out) {
            float ds = step(m.rivers[i]);
            floors[i][K] = std::max(standing[i][K], nodes[ends[i].second].floor);
            for (int k = K - 1; k >= 0; k--) floors[i][k] = std::max(standing[i][k], floors[i][k + 1] + ds);
            nd.floor = std::max(nd.floor, floors[i][0]);
        }
    }
    // Downstream from the springs.
    for (int j : order) {
        Node& nd = nodes[j];
        float l = nd.pin;
        for (int i : nd.in) l = std::min(l, lev[i][K]);
        for (int i : nd.out) l = std::min(l, std::min(m.rivers[i].l0, low[i][0]));
        l = std::max(l, nd.floor);
        for (int i : nd.in) lev[i][K] = l;
        for (int i : nd.out) {
            const RiverSeg& r = m.rivers[i];
            float ds = step(r);
            lev[i][0] = l;
            for (int k = 1; k <= K; k++)
                lev[i][k] = std::max(std::min({lev[i][k - 1] - ds, (float)lerpd(r.l0, r.l1, (double)k / K), low[i][k]}), floors[i][k]);
        }
    }
    for (size_t i = 0; i < n; i++) {
        RiverSeg& r = m.rivers[i];
        if (ends[i].first < 0) {
            for (float f : full[i]) r.cut = std::max(r.cut, fits(r) ? std::abs(f) : 0.0f);
            continue;
        }
        r.fitted = true;
        for (int k = 0; k <= K; k++) {
            r.lev[k] = lev[i][k];
            r.cut = std::max(r.cut, std::abs(full[i][k] - lev[i][k]));
        }
        r.l0 = r.lev[0];
        r.l1 = r.lev[K];
    }
}

std::shared_ptr<PlanetMacro> generatePlanetMacro(const Body& b, const std::atomic<bool>* cancel) {
    auto t0 = std::chrono::steady_clock::now();
    auto m = std::make_shared<PlanetMacro>();
    const SurfaceParams& sp = b.surf;
    bool liquid = sp.liquid == 1 || sp.liquid == 2;
    m->hydrology = isRocky(b.type) && (liquid || sp.erosion > 0.25f);
    int N = m->hydrology ? 384 : b.small ? 128 : 256;
    m->N = N;
    m->S = N + 2 * PlanetMacro::PAD;
    m->kMacro = b.small ? 6 : 7;
    m->hasSea = sp.liquid != 0 && sp.waterFraction > 0;
    m->shape = planetShape(b, m->kMacro);
    Generator gen(b, N, m->kMacro);
    Grid grid(N);
    const int C = grid.count();
    JobSystem& js = JobSystem::get();
    auto cancelled = [&] { return cancel && cancel->load(); };

    std::vector<Fields> F(C);
    js.parallelFor(6 * N, [&](int row) {
        int f = row / N, y = row % N;
        for (int x = 0; x < N; x++) F[grid.id(f, x, y)] = gen.sample(grid.dir(f, x, y));
    });
    if (cancelled()) return nullptr;

    std::vector<float> h(C);
    bool earthlike = b.type == BodyType::Terrestrial || b.type == BodyType::Ocean;
    if (earthlike) {
        // Continental shape from the e-field quantile, then heights.
        std::vector<float> es(C);
        for (int i = 0; i < C; i++) es[i] = F[i].e;
        size_t q = (size_t)std::clamp((double)sp.waterFraction * C, 0.0, (double)C - 1);
        std::nth_element(es.begin(), es.begin() + q, es.end());
        float thr = es[q];
        for (int i = 0; i < C; i++) {
            Fields& fi = F[i];
            float e = fi.e - thr;
            float hh;
            if (e < 0) hh = -150.0f - 4800.0f * (float)smoothstepd(0.0, 0.22, -e) + fi.rift * 1800.0f;
            else hh = 60.0f + 2200.0f * std::pow(e, 1.2f) - fi.rift * 900.0f;
            float land = (float)smoothstepd(-0.04, 0.03, e);
            hh += fi.mtnH * (0.25f + 0.75f * land) + fi.hills * (0.3f + 0.7f * land);
            h[i] = hh;
        }
    } else {
        for (int i = 0; i < C; i++) h[i] = F[i].h;
    }
    // Shift so the requested fraction of the surface lies below the liquid level.
    if (sp.liquid != 0 && sp.waterFraction > 0) {
        std::vector<float> hs = h;
        size_t q = (size_t)std::clamp((double)sp.waterFraction * C, 0.0, (double)C - 1);
        std::nth_element(hs.begin(), hs.begin() + q, hs.end());
        float sea = hs[q];
        for (float& x : h) x -= sea;
    }
    if (cancelled()) return nullptr;

    // Neighbour table across cube faces.
    std::vector<int> nb((size_t)C * 8);
    js.parallelFor(6 * N, [&](int row) {
        int f = row / N, y = row % N;
        for (int x = 0; x < N; x++) {
            int i = grid.id(f, x, y);
            int k = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    if (!dx && !dy) continue;
                    int xx = x + dx, yy = y + dy;
                    int j;
                    if (xx >= 0 && yy >= 0 && xx < N && yy < N) j = grid.id(f, xx, yy);
                    else j = grid.locate(grid.dir(f, xx, yy));
                    nb[(size_t)i * 8 + k++] = j;
                }
        }
    });

    // ---------------- Climate ----------------
    std::vector<float> temp(C), moist(C, 0.5f);
    double cellM = units::PI * 0.5 * b.radius / N;
    std::vector<float> current(C, 0.0f); // how much ocean currents warm or cool a place (C)
    auto computeTemp = [&]() {
        js.parallelFor(6 * N, [&](int row) {
            int f = row / N, y = row % N;
            for (int x = 0; x < N; x++) {
                int i = grid.id(f, x, y);
                dvec3 d = grid.dir(f, x, y);
                double s2 = d.z * d.z;
                double t = sp.meanTempC + sp.tempRangeC * (0.3 - 0.9 * s2);
                if (!b.small) t -= 6.5e-3 * std::max(h[i], 0.0f);
                temp[i] = (float)t + current[i];
            }
        });
    };
    bool hasOcean = sp.liquid != 0 && sp.waterFraction > 0;
    if (hasOcean && sp.liquid <= 2) {
        // Ocean gyres: warm currents run poleward along the east coasts of the
        // subtropics, cold ones towards the equator along the west coasts, where
        // deep water wells up too. Nearer the poles it is the other way round.
        double unit = b.radius / 6.371e6, scale = sp.liquid == 1 ? 1.0 : 0.3;
        js.parallelFor(6 * N, [&](int row) {
            int f = row / N, y = row % N;
            for (int x = 0; x < N; x++) {
                int i = grid.id(f, x, y);
                if (h[i] > 0.0f) continue;
                dvec3 d = grid.dir(f, x, y);
                double alat = std::abs(std::asin(std::clamp(d.z, -1.0, 1.0))) * 180.0 / units::PI;
                double sub = smoothstepd(5.0, 16.0, alat) * (1.0 - smoothstepd(37.0, 45.0, alat));
                double pol = smoothstepd(41.0, 50.0, alat) * (1.0 - smoothstepd(64.0, 74.0, alat));
                if (sub + pol < 0.01) continue;
                double reach[2] = {1e30, 1e30}; // to land in the west and in the east (m)
                for (int k = 0; k < 2; k++) {
                    double step = cellM * 1.5, turn = (k == 0 ? -1.0 : 1.0) * step / (b.radius * std::max(std::sqrt(1.0 - d.z * d.z), 0.05));
                    for (int s = 1; s * step < 3.0e6 * unit; s++) {
                        double c = std::cos(turn * s), n = std::sin(turn * s);
                        if (h[grid.locate(dvec3(c * d.x - n * d.y, n * d.x + c * d.y, d.z))] > 0.0f) {
                            reach[k] = s * step / unit;
                            break;
                        }
                    }
                }
                current[i] = (float)(scale * (sub * (4.5 * std::exp(-reach[0] / 5.0e5) - 6.5 * std::exp(-reach[1] / 6.5e5)) +
                                              pol * (5.0 * std::exp(-reach[1] / 1.2e6) - 4.5 * std::exp(-reach[0] / 6.0e5))));
            }
        });
        // The coasts feel it too, less and less inland.
        std::vector<float> next = current;
        for (int it = 0; it < 10; it++) {
            js.parallelFor(6 * N, [&](int row) {
                int f = row / N, y = row % N;
                for (int x = 0; x < N; x++) {
                    int i = grid.id(f, x, y);
                    if (h[i] <= 0.0f && it >= 2) continue; // (only evened out a little at sea)
                    float s = current[i] * 2.0f;
                    for (int k = 0; k < 8; k++) s += current[nb[(size_t)i * 8 + k]];
                    next[i] = s / 10.0f * (h[i] > 0.0f ? 0.93f : 1.0f);
                }
            });
            current = next;
        }
    }
    computeTemp();
    // RAINFALL_SCALE: debugging, to try a drier or wetter version of a world.
    double rainfall = sp.rainfall * (getenv("RAINFALL_SCALE") ? atof(getenv("RAINFALL_SCALE")) : 1.0);
    if (hasOcean) {
        // Distance inland from the sea, with mountains acting as barriers.
        std::vector<float> coast(C, 1e30f);
        {
            using Item = std::pair<float, int>;
            std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
            for (int i = 0; i < C; i++)
                if (h[i] <= 0) {
                    coast[i] = 0;
                    pq.push({0.0f, i});
                }
            while (!pq.empty()) {
                auto [dc, c] = pq.top();
                pq.pop();
                if (dc > coast[c]) continue;
                for (int k = 0; k < 8; k++) {
                    int n = nb[(size_t)c * 8 + k];
                    float step = (k == 0 || k == 2 || k == 5 || k == 7) ? 1.414f : 1.0f;
                    float climb = std::max(h[n] - std::max(h[c], 0.0f), 0.0f);
                    float cost = dc + step * (float)cellM * (1.0f + climb / 250.0f);
                    if (cost < coast[n]) {
                        coast[n] = cost;
                        pq.push({cost, n});
                    }
                }
            }
        }
        // Moisture carried by prevailing winds from the sea, blocked by mountains.
        js.parallelFor(6 * N, [&](int row) {
            int f = row / N, y = row % N;
            sh::OctaveSet o;
            for (int x = 0; x < N; x++) {
                int i = grid.id(f, x, y);
                dvec3 d = grid.dir(f, x, y);
                double lat = std::asin(std::clamp(d.z, -1.0, 1.0));
                double alat = std::abs(lat) * 180.0 / units::PI;
                if (h[i] <= 0) {
                    moist[i] = 1.0f;
                    continue;
                }
                // Easterly trades below 30 deg, westerlies to 60, polar easterlies beyond.
                double dirSign = alat < 30 ? 1.0 : (alat < 60 ? -1.0 : 1.0);
                dvec3 east = glm::cross(dvec3(0, 0, 1), d);
                if (glm::length2(east) < 1e-12) east = dvec3(1, 0, 0);
                east = glm::normalize(east);
                dvec3 north = glm::cross(d, east);
                double wind = 0.0;
                for (int ray = -1; ray <= 1; ray++) {
                    dvec3 upwind = glm::normalize(east * dirSign + north * (0.35 * ray));
                    double barrier = std::max(h[i], 0.0f);
                    dvec3 p = d;
                    double stepAng = cellM * 2.0 / b.radius;
                    double got = 0.0;
                    for (int s = 1; s <= 110; s++) {
                        dvec3 tang = upwind - p * glm::dot(upwind, p);
                        if (glm::length2(tang) < 1e-12) break;
                        p = glm::normalize(p + glm::normalize(tang) * stepAng);
                        int j = grid.locate(p);
                        if (h[j] <= 0) {
                            double dist = s * cellM * 2.0;
                            got = std::exp(-dist / 4.0e6) * std::exp(-std::max(barrier - std::max(h[i], 0.0f) - 400.0, 0.0) / 1500.0);
                            // Cold water gives little vapour: deserts by the sea.
                            got *= std::clamp(std::exp(0.055 * current[j]), 0.62, 1.15);
                            break;
                        }
                        barrier = std::max(barrier, (double)h[j]);
                    }
                    wind += got / 3.0;
                }
                double nearSea = std::exp(-coast[i] / 9.0e5) * std::clamp(std::exp(0.09 * current[i]), 0.55, 1.12);
                double band = 0.62 + 0.38 * std::cos(lat * 6.0);
                band *= 1.0 - 0.35 * smoothstepd(60.0, 85.0, alat);
                sh::computeOctaves(d, o);
                double n = fbmO(o, 2, 5, gen.seed + 500) * 0.18;
                double mm = std::clamp((0.18 + 0.82 * std::max(wind, nearSea)) * (0.3 + 0.7 * band) * rainfall + n, 0.0, 1.0);
                moist[i] = (float)mm;
            }
        });
        // Diffuse moisture across land (also across cube faces).
        std::vector<float> tmp = moist;
        for (int it = 0; it < 6; it++) {
            js.parallelFor(6 * N, [&](int row) {
                int f = row / N, y = row % N;
                for (int x = 0; x < N; x++) {
                    int i = grid.id(f, x, y);
                    if (h[i] <= 0) continue;
                    float s = moist[i] * 2.0f;
                    for (int k = 0; k < 8; k++) s += moist[nb[(size_t)i * 8 + k]];
                    tmp[i] = s / 10.0f;
                }
            });
            moist.swap(tmp);
        }
        // Mountains wring rain and snow out of the air passing over them: wetter
        // with height. (Their rivers can run out into the deserts below and die
        // there, or end in salt lakes.)
        for (int i = 0; i < C; i++)
            if (h[i] > 0.0f) moist[i] = std::min(1.0f, moist[i] + 0.45f * (float)smoothstepd(600.0, 3000.0, h[i]) * (1.0f - moist[i]));
    } else {
        js.parallelFor(6 * N, [&](int row) {
            int f = row / N, y = row % N;
            sh::OctaveSet o;
            for (int x = 0; x < N; x++) {
                dvec3 d = grid.dir(f, x, y);
                sh::computeOctaves(d, o);
                moist[grid.id(f, x, y)] = std::clamp(0.3f + fbmO(o, 2, 5, gen.seed + 500) * 0.4f, 0.0f, 1.0f);
            }
        });
    }
    if (cancelled()) return nullptr;

    // ---------------- Hydrology and erosion ----------------
    std::vector<float> water(C, -1e6f), lake(C, 0.0f), flow(C, 0.0f), sediment(C, 0.0f);
    std::vector<float> salt(C, 0.0f), marsh(C, 0.0f), karst(C, 0.0f), riverland(C, 0.0f);
    std::vector<int> recv(C, -1);
    // River ends to build once the maps exist (they need the bicubic surface).
    struct PendingEnd {
        int seg, end;
        float level;   // water level the river runs into (sea, lake) or ends at
        double maxLen; // room for a lake delta (m)
        float sed;     // material carried down from eroded uplands
        int c, r;      // cell of the last segment, and the one it runs into
        float peakW = 0.0f; // widest the river was upstream (m)
        bool wash = false;  // a dry wash ending (nothing to build)
    };
    std::vector<PendingEnd> ends;
    std::vector<int> riverAt(C, -1);   // river segment starting at each cell
    std::vector<int> mainUpAt(C, -1);  // main tributary cell of each cell
    std::vector<uint8_t> landAt(C, 0); // dry land that drains on
    if (m->hydrology) {
        std::vector<float> fill(C);
        std::vector<int> order;
        order.reserve(C);
        std::vector<uint8_t> closed(C);
        auto flood = [&]() {
            // Priority-flood with epsilon: every land cell drains to an outlet.
            std::fill(closed.begin(), closed.end(), 0);
            order.clear();
            std::fill(recv.begin(), recv.end(), -1);
            using Item = std::pair<float, int>;
            std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
            float baseLevel = 0.0f;
            if (!hasOcean) {
                // Dry worlds drain into their lowest basins.
                std::vector<float> hs = h;
                size_t q = (size_t)(C * 0.02);
                std::nth_element(hs.begin(), hs.begin() + q, hs.end());
                baseLevel = hs[q];
            }
            for (int i = 0; i < C; i++) {
                if (h[i] <= baseLevel) {
                    closed[i] = 1;
                    fill[i] = h[i];
                    // Seed only cells that touch higher ground.
                    bool coast = false;
                    for (int k = 0; k < 8; k++)
                        if (h[nb[(size_t)i * 8 + k]] > baseLevel) coast = true;
                    if (coast) pq.push({h[i], i});
                }
            }
            if (pq.empty()) {
                int lo = (int)(std::min_element(h.begin(), h.end()) - h.begin());
                closed[lo] = 1;
                fill[lo] = h[lo];
                pq.push({h[lo], lo});
            }
            while (!pq.empty()) {
                auto [fc, c] = pq.top();
                pq.pop();
                order.push_back(c);
                for (int k = 0; k < 8; k++) {
                    int n = nb[(size_t)c * 8 + k];
                    if (closed[n]) continue;
                    closed[n] = 1;
                    fill[n] = std::max(h[n], fc + 0.02f);
                    recv[n] = c;
                    pq.push({fill[n], n});
                }
            }
        };

        // Lake basins: connected hollows below their sill. Each holds a lake that
        // spreads until evaporation from its surface balances the inflow; whatever
        // it cannot evaporate spills over the sill and flows on.
        struct Basin {
            std::vector<int> cells;
            float evap = 0.0f, cap = 0.0f, inflow = 0.0f, level = 0.0f;
            int kind = 0; // 0 lake that overflows, 1 salt lake without outlet, 2 salt pan, 3 dry hollow
        };
        std::vector<Basin> basins;
        std::vector<int> comp(C, -1);
        // Runoff, only where it is wet enough.
        auto runoff = [&](int c) { return 0.02f + 1.4f * std::pow(std::max(moist[c] - 0.18f, 0.0f), 1.3f); };
        // Water lost on the way in hot dry country: evaporation from the channel
        // and seepage into its bed. Small rivers dry up crossing deserts, big ones
        // dwindle (losing streams).
        auto passOn = [&](int c, float f) {
            if (!liquid) return f * (1.0f - 0.015f * (1.0f - moist[c]));
            float arid = (float)smoothstepd(0.42, 0.06, moist[c]);
            if (arid <= 0.0f) return f;
            float heat = std::clamp((temp[c] + 10.0f) / 35.0f, 0.2f, 1.4f);
            return std::max(f * (1.0f - 0.02f * arid * heat) - 1.6f * arid * heat, 0.0f);
        };
        // Net evaporation from a lake surface, in runoff units per cell.
        auto lakeEvap = [&](int c) {
            float pe = 1.7f * std::clamp((temp[c] + 5.0f) / 35.0f, 0.05f, 1.3f) * (1.1f - moist[c]) - 0.2f;
            return std::max(pe, 0.05f);
        };
        auto accumulate = [&]() {
            std::fill(flow.begin(), flow.end(), 0.0f);
            for (Basin& B : basins) {
                B.cap = B.evap;
                B.inflow = 0.0f;
            }
            for (int k = (int)order.size() - 1; k >= 0; k--) {
                int c = order[k];
                flow[c] += runoff(c);
                int r = recv[c], bc = comp[c];
                if (r < 0) {
                    if (bc >= 0) basins[bc].inflow += flow[c]; // a lake or pan without outlet
                    continue;
                }
                if (bc >= 0 && comp[r] == bc) {
                    flow[r] += flow[c];
                    continue;
                }
                if (bc >= 0) {
                    // Over the sill: the lake evaporates what it can.
                    Basin& B = basins[bc];
                    B.inflow += flow[c];
                    float a = std::min(flow[c], B.cap);
                    B.cap -= a;
                    flow[c] -= a;
                    flow[r] += flow[c];
                    continue;
                }
                flow[r] += passOn(c, flow[c]);
            }
        };
        // Outlets first, every cell after the one it drains into.
        auto rebuildOrder = [&]() {
            std::vector<int> start(C + 1, 0), list(C);
            for (int c = 0; c < C; c++)
                if (recv[c] >= 0) start[recv[c] + 1]++;
            for (int c = 0; c < C; c++) start[c + 1] += start[c];
            std::vector<int> pos(start.begin(), start.end() - 1);
            for (int c = 0; c < C; c++)
                if (recv[c] >= 0) list[pos[recv[c]]++] = c;
            order.clear();
            for (int c = 0; c < C; c++)
                if (recv[c] < 0) order.push_back(c);
            for (size_t k = 0; k < order.size(); k++) {
                int c = order[k];
                for (int j = start[c]; j < start[c + 1]; j++) order.push_back(list[j]);
            }
            if ((int)order.size() != C) LOGW("hydrology: %d of %d cells reach an outlet", (int)order.size(), C);
        };

        std::vector<float> h0 = h;
        int iters = 6;
        float K = 0.012f * sp.erosion;
        for (int it = 0; it < iters; it++) {
            flood();
            accumulate();
            if (cancelled()) return nullptr;
            // Implicit stream-power incision (Braun & Willett 2013), outlets first.
            for (int c : order) {
                int r = recv[c];
                if (r < 0 || h[c] <= 0.0f) continue;
                float dist = 1.0f;
                float Fk = K * std::sqrt(flow[c]) / dist;
                float nh = (h[c] + Fk * h[r]) / (1.0f + Fk);
                h[c] = std::max(nh, h[r] + 0.05f);
            }
            // Gentle hillslope diffusion so valleys widen.
            std::vector<float> hn = h;
            js.parallelFor(6 * N, [&](int row) {
                int f = row / N, y = row % N;
                for (int x = 0; x < N; x++) {
                    int i = grid.id(f, x, y);
                    if (h[i] <= 0) continue;
                    float s = 0;
                    for (int k = 0; k < 8; k++) s += h[nb[(size_t)i * 8 + k]];
                    hn[i] = h[i] + 0.08f * (s / 8.0f - h[i]);
                }
            });
            h.swap(hn);
        }
        computeTemp();
        flood();
        for (int i = 0; i < C; i++) sediment[i] = std::clamp((h0[i] - h[i]) / 300.0f, 0.0f, 1.0f);

        // Find the basins.
        if (liquid) {
            auto inBasin = [&](int c) { return fill[c] - h[c] > 0.5f && !(hasOcean && h[c] <= 0.0f); };
            for (int i = 0; i < C; i++) {
                if (comp[i] >= 0 || !inBasin(i)) continue;
                int id = (int)basins.size();
                basins.emplace_back();
                Basin& B = basins.back();
                std::vector<int> stack{i};
                comp[i] = id;
                while (!stack.empty()) {
                    int c = stack.back();
                    stack.pop_back();
                    B.cells.push_back(c);
                    for (int k = 0; k < 8; k++) {
                        int n = nb[(size_t)c * 8 + k];
                        if (comp[n] >= 0 || !inBasin(n)) continue;
                        comp[n] = id;
                        stack.push_back(n);
                    }
                }
                for (int c : B.cells) B.evap += lakeEvap(c);
            }
        }
        accumulate();
        // Settle the basins. Overflowing lakes stay full to the sill. The others
        // shrink: the lake covers the lowest ground until it evaporates all the
        // inflow (a salt lake); with too little water for a lasting lake the floor
        // is a salt pan that floods now and then, or a dry hollow. Their floors
        // then drain to the lake or pan instead of towards the sill.
        bool rerouted = false;
        int nKind[4] = {0, 0, 0, 0};
        for (int bi = 0; bi < (int)basins.size(); bi++) {
            Basin& B = basins[bi];
            if (B.inflow > B.evap) {
                B.kind = 0;
                B.level = 1e30f;
                for (int c : B.cells) B.level = std::min(B.level, fill[c]);
                nKind[0]++;
                continue;
            }
            rerouted = true;
            std::sort(B.cells.begin(), B.cells.end(), [&](int a, int b2) { return h[a] < h[b2]; });
            float acc = 0.0f;
            size_t n = 0;
            while (n < B.cells.size() && acc + lakeEvap(B.cells[n]) <= B.inflow) acc += lakeEvap(B.cells[n++]);
            std::vector<int> seeds;
            if (n >= 3) {
                B.kind = 1;
                float hn = h[B.cells[n - 1]];
                float frac = n < B.cells.size() ? (B.inflow - acc) / lakeEvap(B.cells[n]) : 0.0f;
                float next = n < B.cells.size() ? h[B.cells[n]] : hn;
                B.level = std::max(hn + 0.5f, hn + (next - hn) * frac);
                for (size_t k = 0; k < n; k++) seeds.push_back(B.cells[k]);
            } else {
                B.kind = B.inflow > 0.05f ? 2 : 3;
                B.level = h[B.cells[0]];
                seeds.push_back(B.cells[0]);
            }
            nKind[B.kind]++;
            // (Listed for the riverend command whether or not a river reaches it.)
            if (B.kind == 1 || B.kind == 2) {
                dvec3 at = grid.dir(B.cells[0] / (N * N), B.cells[0] % N, (B.cells[0] / N) % N);
                dvec3 east = glm::normalize(glm::cross(dvec3(0, 0, 1), at) + dvec3(1e-9, 0, 0));
                m->mouths.push_back({B.kind == 1 ? END_SALT_LAKE : END_SALT_PAN, at, east, 0.0f,
                                     (float)(std::sqrt((double)std::max(n, (size_t)1)) * cellM)});
            }
            // Salt: the brine itself and the evaporite flats around it, or the pan.
            if (B.kind != 3) {
                float saltTo = B.kind == 1 ? 1.7f * B.inflow : 3.0f * B.inflow;
                float acc2 = 0.0f;
                for (size_t k = 0; k < B.cells.size(); k++) {
                    if (k > 0 && acc2 > saltTo) break;
                    salt[B.cells[k]] = 1.0f;
                    acc2 += lakeEvap(B.cells[k]);
                }
            }
            // Drain the floor towards the lake or pan.
            for (int c : B.cells) closed[c] = 0;
            using Item = std::pair<float, int>;
            std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
            for (int s : seeds) {
                closed[s] = 1;
                recv[s] = -1;
                fill[s] = B.kind == 1 ? B.level : h[s];
                pq.push({fill[s], s});
            }
            while (!pq.empty()) {
                auto [fc, c] = pq.top();
                pq.pop();
                for (int k = 0; k < 8; k++) {
                    int nn = nb[(size_t)c * 8 + k];
                    if (closed[nn] || comp[nn] != bi) continue;
                    closed[nn] = 1;
                    fill[nn] = std::max(h[nn], fc + 0.02f);
                    recv[nn] = c;
                    pq.push({fill[nn], nn});
                }
            }
        }
        if (rerouted) {
            rebuildOrder();
            accumulate();
        }
        if (!basins.empty())
            LOGI("lake basins: %d overflowing, %d salt lakes, %d salt pans, %d dry hollows", nKind[0], nKind[1], nKind[2], nKind[3]);
        if (getenv("RIVER_STATS")) {
            // What reaches the closed basins: total inflow and the biggest single inflow.
            std::vector<float> bigIn(basins.size(), 0.0f);
            for (int c = 0; c < C; c++) {
                int r = recv[c];
                if (r >= 0 && comp[r] >= 0 && comp[c] != comp[r]) bigIn[comp[r]] = std::max(bigIn[comp[r]], flow[c]);
            }
            for (size_t bi = 0; bi < basins.size(); bi++)
                if (basins[bi].kind != 0)
                    LOGI("  basin %zu kind %d: %zu cells, inflow %.2f (largest stream %.2f), evaporation %.2f", bi, basins[bi].kind,
                         basins[bi].cells.size(), basins[bi].inflow, bigIn[bi], basins[bi].evap);
            int nr = 0, nrDry = 0, nrLoss = 0;
            for (int c = 0; c < C; c++)
                if (flow[c] >= 28.0f && h[c] > 0.0f && lake[c] == 0.0f && recv[c] >= 0) {
                    nr++;
                    if (moist[c] < 0.3f) nrDry++;
                    if (recv[c] >= 0 && flow[recv[c]] < flow[c]) nrLoss++;
                }
            LOGI("river cells %d, in dry country %d, losing water %d", nr, nrDry, nrLoss);
        }

        // Lakes, and the water level everywhere else (what rivers run at).
        for (int i = 0; i < C; i++) {
            if (hasOcean && h[i] <= 0) {
                water[i] = 0.0f;
                continue;
            }
            water[i] = fill[i];
            int bc = comp[i];
            if (bc < 0) continue;
            const Basin& B = basins[bc];
            if (B.kind == 0 || (B.kind == 1 && h[i] < B.level)) {
                lake[i] = 1.0f;
                water[i] = B.level;
            }
        }
        // Material eroded upstream, carried down to the mouths (it builds deltas).
        std::vector<float> sedFlux(C, 0.0f);
        for (int k = (int)order.size() - 1; k >= 0; k--) {
            int c = order[k];
            sedFlux[c] += sediment[c];
            if (recv[c] >= 0) sedFlux[recv[c]] += sedFlux[c];
        }
        if (liquid && earthlike) {
            js.parallelFor(6 * N, [&](int row) {
                int f = row / N, y = row % N;
                sh::OctaveSet o;
                for (int x = 0; x < N; x++) {
                    int i = grid.id(f, x, y);
                    if (h[i] <= 0.0f || lake[i] > 0.0f) continue;
                    // Limestone country: dissolved by water, so not in deserts; not on mountains.
                    sh::computeOctaves(grid.dir(f, x, y), o);
                    float n = fbmO(o, 3, 6, gen.seed + 900);
                    karst[i] = (float)(smoothstepd(0.2, 0.5, n) * smoothstepd(0.28, 0.45, moist[i]) *
                                       (1.0 - smoothstepd(0.35, 0.6, F[i].rough)) * smoothstepd(-8.0, 0.0, temp[i]));
                    // Swamps on wet, low, flat ground along big rivers.
                    marsh[i] = (float)(0.7 * smoothstepd(0.72, 0.9, moist[i]) * (1.0 - smoothstepd(8.0, 40.0, h[i])) *
                                       smoothstepd(60.0, 400.0, flow[i]) * smoothstepd(0.0, 5.0, temp[i]));
                }
            });
        }

        // Rivers along high-flow paths.
        float riverThresh = 28.0f;
        std::vector<int> riverIdx(C, -1), mainUp(C, -1);
        std::vector<float> upFlow(C, 0.0f), peak(C, 0.0f);
        std::vector<uint8_t> tribs(C, 0);
        auto isRiver = [&](int c) { return flow[c] >= riverThresh && h[c] > 0.0f && lake[c] == 0.0f && recv[c] >= 0; };
        // Dry country drains through washes (wadis, arroyos) that carry water
        // only after rare storms: wherever a big catchment of arid land drains.
        std::vector<float> area(C, 0.0f);
        for (int k = (int)order.size() - 1; k >= 0; k--) {
            int c = order[k];
            area[c] += 1.0f;
            if (recv[c] >= 0) area[recv[c]] += area[c];
        }
        auto isWash = [&](int c) {
            return liquid && !isRiver(c) && area[c] >= 120.0f && moist[c] < 0.4f && h[c] > 0.0f && lake[c] == 0.0f && recv[c] >= 0;
        };
        for (int c = 0; c < C; c++) {
            int r = recv[c];
            if (r < 0) continue;
            if (flow[c] > upFlow[r]) {
                upFlow[r] = flow[c];
                mainUp[r] = c;
            }
            if (isRiver(c) && tribs[r] < 255) tribs[r]++;
        }
        // The largest flow seen along the main stem (rivers that dry up remember it).
        for (int k = (int)order.size() - 1; k >= 0; k--) {
            int c = order[k];
            peak[c] = std::max(flow[c], mainUp[c] >= 0 ? peak[mainUp[c]] : 0.0f);
        }
        // Karst: some rivers vanish into a swallow hole, run underground for a
        // few cells below a dry valley, and come back up at a spring.
        std::vector<uint8_t> under(C, 0), sinkAt(C, 0), springAt(C, 0);
        for (int k = (int)order.size() - 1; k >= 0; k--) {
            int c = order[k];
            if (!isRiver(c) || under[c] || springAt[c] || karst[c] < 0.5f || flow[c] > 400.0f) continue;
            Rng kr(hashCombine(gen.seed, (uint64_t)c, 0x5c1ull));
            if (!kr.chance(0.07 * karst[c])) continue;
            int len = kr.irange(2, 4);
            std::vector<int> path;
            int x = recv[c];
            for (int j = 0; j <= len; j++) {
                if (x < 0 || !isRiver(x) || under[x] || sinkAt[x] || tribs[x] > 1) break;
                path.push_back(x);
                x = recv[x];
            }
            if ((int)path.size() != len + 1) continue;
            sinkAt[c] = 1;
            for (int j = 0; j < len; j++) under[path[j]] = 1;
            springAt[path[len]] = 1;
        }
        float wScale = sp.liquid == 2 ? 4.0f : 5.0f;
        for (int c = 0; c < C; c++) {
            bool wash = isWash(c);
            if (!isRiver(c) && !wash) continue;
            int r = recv[c];
            RiverSeg s;
            s.p0 = grid.dir(c / (N * N), c % N, (c / N) % N);
            s.p1 = grid.dir(r / (N * N), r % N, (r / N) % N);
            int up = mainUp[c];
            s.prev = up >= 0 ? grid.dir(up / (N * N), up % N, (up / N) % N) : s.p0 * 2.0 - s.p1;
            int rr = recv[r];
            s.next = rr >= 0 ? grid.dir(rr / (N * N), rr % N, (rr / N) % N) : s.p1 * 2.0 - s.p0;
            // Width from the flow at each end (a losing stream narrows).
            s.w0 = wScale * std::sqrt(flow[c]);
            s.w1 = wScale * std::sqrt(isRiver(r) ? flow[r] : std::max(flow[r], flow[c]));
            // Levels from the depression-filled surface, which strictly decreases
            // downstream (the terrain itself can dip in a hollow on the way).
            bool intoSea = hasOcean && h[r] <= 0;
            s.l1 = intoSea ? 0.0f : (lake[r] > 0 ? water[r] : std::max(fill[r], 0.0f));
            s.l0 = std::max(std::max(fill[c], 0.0f), s.l1 + 0.02f);
            if (!liquid) s.l0 = s.l1 = -1e6f; // dry channels
            // (Dry kinds keep their levels, so they join wet channels smoothly.)
            if (under[c]) {
                s.kind = RIVER_KARST; // dry valley over the underground river
                s.w0 *= 0.6f;
                s.w1 *= 0.6f;
            }
            if (wash) {
                s.kind = RIVER_DRY;
                s.w0 = 2.2f * std::sqrt(area[c]);
                s.w1 = 2.2f * std::sqrt(isWash(r) ? area[r] : area[c]);
            }
            if (sinkAt[c]) s.sink = std::clamp(s.w1 * 2.0f + 60.0f, 80.0f, 250.0f);
            if (springAt[c]) s.w0 = 0.0f;
            s.seed = (uint32_t)hashCombine(gen.seed, (uint64_t)c);
            riverIdx[c] = (int)m->rivers.size();
            m->rivers.push_back(s);
        }
        // How each river ends, where it does not flow on into another.
        std::vector<int> endAt(C, -1);
        int nSinks = 0;
        for (int c = 0; c < C; c++) {
            int si = riverIdx[c];
            if (si < 0) continue;
            if (sinkAt[c]) {
                const RiverSeg& s = m->rivers[si];
                m->mouths.push_back({END_SINKHOLE, s.p1, glm::normalize(s.p1 - s.p0), s.w1, s.sink});
                nSinks++;
            }
            int r = recv[c];
            RiverSeg& s = m->rivers[si];
            bool wash = s.kind == RIVER_DRY;
            if (riverIdx[r] >= 0) {
                // Flows on, unless the water runs out here and a dry wash carries on.
                if (wash || m->rivers[riverIdx[r]].kind != RIVER_DRY) continue;
            } else if (wash) {
                // A wash ends where it reaches a salt pan or salt lake (or the sea).
                int bk = comp[r] >= 0 ? basins[comp[r]].kind : -1;
                if (bk == 1 || bk == 2) {
                    int end = bk == 1 ? END_SALT_LAKE : END_SALT_PAN;
                    endAt[c] = end;
                    PendingEnd pe{si, end, s.l1, 0.0, sedFlux[c], c, r};
                    pe.wash = true;
                    ends.push_back(pe);
                }
                continue;
            }
            Rng er(s.seed ^ 0xe4d5ull);
            int end;
            float level = s.l1;
            double room = 0.0;
            if (riverIdx[r] >= 0) {
                // Dried up: a big river spreads over flat ground into an inland delta first.
                double slope = std::max(h[c] - h[r], 0.0f) / cellM;
                end = (peak[c] >= 150.0f && slope < 1e-3) || getenv("FORCE_INLAND") ? END_INLAND_DELTA : END_DRIES_UP;
            } else if (hasOcean && h[r] <= 0.0f) {
                // Delta where the river brings more sediment than waves and tides
                // carry away; otherwise a drowned valley (estuary).
                float energy = (float)er.uniform();
                float supply = std::min(std::log10(1.0f + sedFlux[c]) / 1.3f, 1.5f); // ~1 for the top tenth
                if (supply < 0.25f + 0.75f * energy) end = END_ESTUARY;
                else if (energy < 0.25f && supply > 0.7f) end = END_DELTA_BIRDSFOOT;
                else if (energy < 0.5f) end = END_DELTA_LOBATE;
                else end = er.chance(0.5) ? END_DELTA_CUSPATE : END_DELTA_TIDAL;
                level = 0.0f;
            } else if (lake[r] > 0.0f) {
                end = basins[comp[r]].kind == 1 ? END_SALT_LAKE : END_LAKE_DELTA;
                level = water[r];
                room = std::sqrt((double)basins[comp[r]].cells.size()) * cellM;
            } else if (comp[r] >= 0 && recv[r] < 0) {
                // Onto the floor of a closed basin.
                int kind = basins[comp[r]].kind;
                end = kind == 3 ? END_DRIES_UP : (flow[c] >= 40.0f ? END_INLAND_DELTA : END_SALT_PAN);
            } else {
                // Dried up on the way. Big rivers spread over flat ground into an
                // inland delta first.
                double slope = std::max(h[c] - h[r], 0.0f) / cellM;
                end = (peak[c] >= 150.0f && slope < 1e-3) ? END_INLAND_DELTA : END_DRIES_UP;
            }
            endAt[c] = end;
            ends.push_back({si, end, level, room, sedFlux[c], c, r});
        }
        if (getenv("RIVER_STATS")) {
            std::vector<float> sv;
            for (const PendingEnd& e : ends)
                if (e.end <= END_DELTA_TIDAL) sv.push_back(e.sed);
            std::sort(sv.begin(), sv.end());
            if (!sv.empty())
                LOGI("sea mouth sediment: p10 %.2f p50 %.2f p90 %.2f max %.2f", sv[sv.size() / 10], sv[sv.size() / 2], sv[sv.size() * 9 / 10], sv.back());
        }
        int nEnd[END_COUNT] = {};
        for (const PendingEnd& e : ends) nEnd[e.end]++;
        nEnd[END_SINKHOLE] = nSinks;
        std::string es;
        for (int e = 0; e < END_COUNT; e++) es += std::string(e ? ", " : "") + riverEndName(e) + " " + std::to_string(nEnd[e]);
        LOGI("river ends: %s", es.c_str());

        // Along each river: distance from the source, meanders, and the estuary.
        {
            double R = b.radius;
            auto segLen = [&](const RiverSeg& s) { return std::acos(std::clamp(glm::dot(s.p0, s.p1), -1.0, 1.0)) * R; };
            // Distance to an estuary mouth, outlets first (flood order).
            std::vector<float> toMouth(m->rivers.size(), -1.0f);
            for (int c : order) {
                int si = riverIdx[c];
                if (si < 0) continue;
                int r = recv[c];
                float down = riverIdx[r] >= 0 ? toMouth[riverIdx[r]]
                                               : ((endAt[c] == END_ESTUARY || endAt[c] == END_DELTA_TIDAL) ? 0.0f : -1.0f);
                toMouth[si] = down < 0.0f ? -1.0f : down + (float)segLen(m->rivers[si]);
            }
            // Sources first: distance along the main stem, and meander continuity.
            for (int k = (int)order.size() - 1; k >= 0; k--) {
                int c = order[k];
                int si = riverIdx[c];
                if (si < 0) continue;
                RiverSeg& s = m->rivers[si];
                int up = mainUp[c];
                const RiverSeg* u = (up >= 0 && riverIdx[up] >= 0) ? &m->rivers[riverIdx[up]] : nullptr;
                double L = segLen(s);
                s.s0 = u ? u->s1 : 0.0f;
                s.s1 = s.s0 + (float)L;
                s.u0 = u ? u->u1 : 0.0f;
                // Meander wavelength ~12 channel widths; bends are larger on gentle
                // lowland slopes than on steep upland ones.
                double w = std::max(0.5 * (s.w0 + s.w1), 10.0);
                Rng mr(s.seed ^ 0x3ea7ull);
                // (Along the channel; no two rivers keep to quite the same.)
                double lambda = std::max(13.0 * w, 120.0) * std::exp(mr.range(-0.3, 0.35));
                s.halfWaves = std::max(1, (int)std::lround(2.0 * L / lambda));
                double slope = s.l0 > -1e5f ? std::max(s.l0 - s.l1, 0.0f) / std::max(L, 1.0) : 1e-3;
                double sinuosity = std::clamp(1.0 - std::log10(std::max(slope, 1e-6) * 1e4) * 0.35, 0.15, 1.2);
                s.winding = (float)(1.05 * std::sqrt(sinuosity));
                // Keep the bend direction going across segment ends.
                s.side = u ? u->side * ((u->halfWaves & 1) ? -1.0f : 1.0f) : (mr.uniform() < 0.5 ? -1.0f : 1.0f);
                // Estuary: the channel widens into a funnel over its last ~25 widths.
                float tm = toMouth[si];
                if (tm >= 0.0f && liquid) {
                    float L0 = tm, L1 = std::max(tm - (float)L, 0.0f);
                    s.w0 *= 1.0f + 2.5f * std::exp(-L0 / (25.0f * std::max(s.w0, 1.0f)));
                    s.w1 *= 1.0f + 2.5f * std::exp(-L1 / (25.0f * std::max(s.w1, 1.0f)));
                }
                s.u1 = s.u0 + (float)(L / std::max(0.5 * (s.w0 + s.w1), 1.0));
            }
        }
        // The country along the rivers.
        for (int c = 0; c < C; c++) {
            if (riverIdx[c] < 0) continue;
            for (int x : {c, recv[c]}) {
                riverland[x] = 1.0f;
                for (int k = 0; k < 8; k++) riverland[nb[(size_t)x * 8 + k]] = std::max(riverland[nb[(size_t)x * 8 + k]], 0.6f);
            }
        }
        // Geography: basins, rivers from source to mouth, lakes.
        {
            Geography& geo = m->geo;
            // Solid angle of a cell times R^2.
            auto cellArea = [&](int c) {
                double u = std::tan(((c % N + 0.5) * 2.0 / N - 1.0) * units::PI * 0.25), v = std::tan((((c / N) % N + 0.5) * 2.0 / N - 1.0) * units::PI * 0.25);
                double d = units::PI * 0.5 / N * b.radius;
                return d * d * (1.0 + u * u) * (1.0 + v * v) / std::pow(1.0 + u * u + v * v, 1.5);
            };
            auto dirOf = [&](int c) { return grid.dir(c / (N * N), c % N, (c / N) % N); };
            auto isSea = [&](int c) { return hasOcean && h[c] <= 0.0f && lake[c] == 0.0f; };
            // (Outlets come first in the order.)
            std::vector<int> root(C, -1);
            std::vector<double> drained(C, 0.0), size(C, 0.0);
            for (int c : order)
                if (!isSea(c)) root[c] = recv[c] < 0 || isSea(recv[c]) ? c : root[recv[c]];
            for (int k = (int)order.size() - 1; k >= 0; k--) {
                int c = order[k];
                if (root[c] < 0) continue;
                double a = cellArea(c);
                geo.landArea += a;
                drained[c] += a;
                size[root[c]] += a;
                if (recv[c] >= 0) drained[recv[c]] += drained[c];
            }
            geo.landShare = geo.landArea / (4.0 * units::PI * b.radius * b.radius);
            std::vector<int> roots;
            for (int c = 0; c < C; c++)
                if (root[c] == c) roots.push_back(c);
            std::sort(roots.begin(), roots.end(), [&](int x, int y) { return size[x] > size[y]; });
            std::vector<int> number(C, -1);
            for (size_t k = 0; k < roots.size(); k++) {
                number[roots[k]] = (int)k;
                Geography::Basin bs;
                bs.area = size[roots[k]];
                bs.outlet = dirOf(roots[k]);
                bs.inland = recv[roots[k]] < 0;
                geo.basins.push_back(bs);
            }
            geo.basinOf.resize(C);
            for (int c = 0; c < C; c++) geo.basinOf[c] = root[c] < 0 ? -1 : number[root[c]];
            // Rivers: main stems up from every mouth and every confluence they lose.
            auto wet = [&](int c) { return isRiver(c) || lake[c] > 0.0f; };
            struct Stem {
                int mouth;
                double length;
            };
            std::vector<Stem> stems;
            for (int c = 0; c < C; c++) {
                if (!isRiver(c)) continue;
                int r = recv[c];
                if (r >= 0 && !isSea(r) && wet(r) && mainUp[r] == c) continue; // goes on
                double len = 0.0;
                for (int x = c, u; (u = mainUp[x]) >= 0 && wet(u); x = u) len += glm::length(dirOf(u) - dirOf(x)) * b.radius;
                stems.push_back({c, len});
            }
            std::sort(stems.begin(), stems.end(), [](const Stem& x, const Stem& y) { return x.length > y.length; });
            for (size_t k = 0; k < std::min<size_t>(stems.size(), 150); k++) {
                int c = stems[k].mouth, r = recv[c];
                Geography::River rv;
                rv.name = makeName(hashCombine(gen.seed, (uint64_t)c, 0x71ull));
                rv.length = stems[k].length;
                rv.area = drained[c];
                rv.width = wScale * std::sqrt(flow[c]);
                rv.into = r < 0 ? 3 : isSea(r) ? 0 : lake[r] > 0.0f ? 1 : isRiver(r) ? 2 : 3;
                rv.path.push_back(dirOf(r >= 0 ? r : c));
                rv.path.push_back(dirOf(c));
                for (int x = c, u; (u = mainUp[x]) >= 0 && wet(u); x = u) rv.path.push_back(dirOf(u));
                std::reverse(rv.path.begin(), rv.path.end());
                int bi = geo.basinOf[c];
                if (bi >= 0 && geo.basins[bi].river < 0) geo.basins[bi].river = (int)geo.rivers.size(), geo.basins[bi].name = rv.name;
                geo.rivers.push_back(std::move(rv));
            }
            for (size_t k = 0; k < std::min<size_t>(geo.basins.size(), 60); k++)
                if (geo.basins[k].name.empty()) geo.basins[k].name = makeName(hashCombine(gen.seed, (uint64_t)roots[k], 0x72ull));
            for (size_t bi = 0; bi < basins.size(); bi++) {
                Geography::Lake lk;
                dvec3 mid(0.0);
                int first = -1;
                for (int c : basins[bi].cells) {
                    if (lake[c] == 0.0f) continue;
                    if (first < 0) first = c;
                    double a = cellArea(c);
                    lk.area += a;
                    mid += dirOf(c) * a;
                }
                if (first < 0) continue;
                lk.name = makeName(hashCombine(gen.seed, (uint64_t)first, 0x73ull));
                lk.level = basins[bi].level;
                lk.salt = basins[bi].kind == 1;
                lk.at = glm::normalize(mid);
                geo.lakes.push_back(lk);
            }
            std::sort(geo.lakes.begin(), geo.lakes.end(), [](const Geography::Lake& x, const Geography::Lake& y) { return x.area > y.area; });
            if (geo.lakes.size() > 200) geo.lakes.resize(200);
        }
        // Keep what the river ends need after packing.
        riverAt = riverIdx;
        mainUpAt = mainUp;
        for (int i = 0; i < C; i++) landAt[i] = (h[i] > 0.0f && lake[i] == 0.0f && recv[i] >= 0) ? 1 : 0;
        for (PendingEnd& e : ends) e.peakW = wScale * std::sqrt(peak[e.c]);
    } else {
        for (int i = 0; i < C; i++) water[i] = (sp.liquid != 0 && h[i] <= 0) ? 0.0f : -1e6f;
    }
    if (sp.liquid == 3)
        for (int i = 0; i < C; i++) water[i] = h[i] <= 0 ? 0.0f : -1e6f;

    if (liquid && sp.liquid == 1) {
        // Lakes dampen the country around them.
        std::vector<float> breath(C), next(C);
        for (int i = 0; i < C; i++) breath[i] = lake[i] > 0.0f ? 1.0f : 0.0f;
        for (int it = 0; it < 4; it++) {
            for (int i = 0; i < C; i++) {
                float s = breath[i] * 2.0f;
                for (int k = 0; k < 8; k++) s += breath[nb[(size_t)i * 8 + k]];
                next[i] = s / 10.0f;
            }
            breath.swap(next);
        }
        for (int i = 0; i < C; i++)
            if (h[i] > 0.0f) moist[i] += 0.3f * std::min(breath[i] * 1.5f, 1.0f) * (1.0f - moist[i]);
    }

    if (b.type == BodyType::Terrestrial || b.type == BodyType::Ocean) {
        Geography& geo = m->geo;
        geo.plates = (int)gen.plates.size();
        geo.plateOf.resize(C);
        geo.plateEdge.resize(C);
        js.parallelFor(6 * N, [&](int row) {
            for (int x = 0; x < N; x++) {
                int i = grid.id(row / N, x, row % N);
                float edge;
                geo.plateOf[i] = (uint8_t)gen.plateAt(grid.dir(row / N, x, row % N), edge);
                geo.plateEdge[i] = (int8_t)std::lround(edge * 100.0f);
            }
        });
    }

    // ---------------- Pack into padded maps ----------------
    int S = m->S;
    m->d0.assign((size_t)6 * S * S * 4, 0.0f);
    m->d1.assign((size_t)6 * S * S * 4, 0.0f);
    m->d2.assign((size_t)6 * S * S * 4, 0.0f);
    std::vector<float> lakeLevel(C, -1e30f);
    for (int i = 0; i < C; i++)
        if (lake[i] > 0.0f) lakeLevel[i] = water[i];
    for (int it = 0; it < 5; it++) {
        std::vector<float> next = lakeLevel;
        for (int i = 0; i < C; i++) {
            if (lakeLevel[i] > -1e29f) continue;
            for (int k = 0; k < 8; k++) next[i] = std::max(next[i], lakeLevel[nb[(size_t)i * 8 + k]]);
        }
        lakeLevel.swap(next);
    }
    for (int i = 0; i < C; i++)
        if (lakeLevel[i] < -1e29f) lakeLevel[i] = h[i];
    auto put = [&](int f, int x, int y, int i) {
        size_t k = m->idx(f, x, y) * 4;
        m->d0[k + 0] = h[i];
        m->d0[k + 1] = water[i];
        m->d0[k + 2] = lake[i];
        m->d0[k + 3] = lakeLevel[i];
        float extra = F[i].extra;
        if (earthlike) extra = sediment[i];
        m->d1[k + 0] = temp[i];
        m->d1[k + 1] = moist[i];
        m->d1[k + 2] = F[i].rough;
        m->d1[k + 3] = extra;
        m->d2[k + 0] = salt[i];
        m->d2[k + 1] = marsh[i];
        m->d2[k + 2] = karst[i];
        m->d2[k + 3] = riverland[i];
    };
    for (int f = 0; f < 6; f++)
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) put(f, x, y, grid.id(f, x, y));
    // Borders from neighbouring faces (nearest cell is enough for the padding).
    for (int f = 0; f < 6; f++)
        for (int y = -PlanetMacro::PAD; y < N + PlanetMacro::PAD; y++)
            for (int x = -PlanetMacro::PAD; x < N + PlanetMacro::PAD; x++) {
                if (x >= 0 && y >= 0 && x < N && y < N) continue;
                put(f, x, y, grid.locate(grid.dir(f, x, y)));
            }
    m->minH = *std::min_element(h.begin(), h.end());
    m->maxH = *std::max_element(h.begin(), h.end());
    m->minSurf = m->maxH;
    for (size_t k = 0; k < m->d0.size(); k += 4) m->minSurf = std::min(m->minSurf, std::max(m->d0[k], m->d0[k + 1]));

    // ---------------- River ends: deltas, inland deltas, dry washes ----------------
    if (m->hydrology && liquid && !ends.empty()) {
        const double R = b.radius;
        const float wScale = sp.liquid == 2 ? 4.0f : 5.0f;
        auto angle = [](const dvec3& a, const dvec3& c) { return std::acos(std::clamp(glm::dot(a, c), -1.0, 1.0)); };
        auto tangentOf = [](const dvec3& p, const dvec3& v) { return glm::normalize(v - p * glm::dot(v, p) + dvec3(1e-15)); };
        auto macroAt = [&](const dvec3& p) {
            vec4 a, c;
            m->sample(p, a, c);
            return a;
        };
        auto cellDir = [&](int c) { return grid.dir(c / (N * N), c % N, (c / N) % N); };
        // Distributary networks. Branches split a few times on the way to the
        // front; the land (or marsh) each one builds is a band around it.
        struct Style {
            int maxDepth;
            double pSplit, splitA, splitB, spreadA, spreadB, halfAngle, tipA, tipB;
            float wTip, meanderK, tipBand;
        };
        enum { ST_LOBATE, ST_BIRDSFOOT, ST_CUSPATE, ST_TIDAL, ST_LAKE, ST_WETLAND };
        static const Style styles[] = {
            {3, 0.85, 0.25, 0.45, 0.30, 0.50, 1.00, 0.85, 1.10, 0.90f, 0.5f, 0.6f}, // lobate (river-dominated)
            {2, 0.90, 0.35, 0.55, 0.18, 0.32, 0.55, 1.00, 1.30, 0.90f, 0.3f, 0.8f}, // bird's foot
            {1, 0.40, 0.50, 0.70, 0.25, 0.35, 0.35, 0.95, 1.05, 0.90f, 0.4f, 0.6f}, // cuspate (wave-dominated)
            {4, 0.80, 0.20, 0.35, 0.12, 0.25, 0.60, 0.90, 1.10, 1.25f, 0.3f, 0.6f}, // tidal: channels widen seaward
            {2, 0.80, 0.30, 0.50, 0.30, 0.50, 0.90, 0.85, 1.10, 0.90f, 0.5f, 0.6f}, // into a lake
            {3, 0.85, 0.20, 0.40, 0.30, 0.55, 1.10, 0.80, 1.10, 0.00f, 0.8f, 0.7f}, // inland delta: dries out
        };
        // Builds the network from apex along axis, appends its segments, and
        // returns the band at the apex (for the river arriving there).
        auto buildFan = [&](const dvec3& apex, const dvec3& axis, double L, float w0, float levelApex, float levelFront,
                            bool terrainLevels, int kind, int style, uint64_t seed, float u0, float s0, const dvec3& prevP) {
            const Style& S = styles[style];
            Rng fr(seed);
            dvec3 across = glm::normalize(glm::cross(apex, axis));
            struct Node {
                double x, y;
                float w, wIn;
                int parent;
                bool tip;
                int firstChild;
                double pathLen;
            };
            std::vector<Node> nodes;
            nodes.push_back({0.0, 0.0, w0, w0, -1, false, -1, 0.0});
            struct Work {
                int node;
                double ang;
                float w;
                int depth;
                double toGo;
            };
            std::vector<Work> stack{{0, 0.0, w0, 0, L}};
            double pieceLen = std::max(L / 7.0, 300.0);
            while (!stack.empty()) {
                Work wk = stack.back();
                stack.pop_back();
                bool split = wk.depth < S.maxDepth && wk.w > 6.0f && nodes.size() < 300 && fr.chance(S.pSplit);
                double len = wk.toGo * (split ? fr.range(S.splitA, S.splitB) : fr.range(S.tipA, S.tipB));
                int pieces = std::clamp((int)std::lround(len / pieceLen), 1, 8);
                float wEnd = split ? wk.w * (S.wTip > 1.0f ? S.wTip : 0.95f) : wk.w * S.wTip;
                double a = wk.ang;
                int node = wk.node;
                for (int i = 1; i <= pieces; i++) {
                    a = std::clamp(a + fr.range(-0.12, 0.12), -S.halfAngle, S.halfAngle);
                    Node nd;
                    nd.x = nodes[node].x + std::cos(a) * len / pieces;
                    nd.y = nodes[node].y + std::sin(a) * len / pieces;
                    nd.wIn = i == 1 ? wk.w : nodes[node].w;
                    nd.w = (float)lerpd(wk.w, wEnd, (double)i / pieces);
                    nd.parent = node;
                    nd.tip = false;
                    nd.firstChild = -1;
                    nd.pathLen = nodes[node].pathLen + len / pieces;
                    if (nodes[node].firstChild < 0) nodes[node].firstChild = (int)nodes.size();
                    nodes.push_back(nd);
                    node = (int)nodes.size() - 1;
                }
                if (split) {
                    double f = fr.range(0.35, 0.65), spr = fr.range(S.spreadA, S.spreadB);
                    float kw = S.wTip > 1.0f ? 1.0f : 1.08f;
                    double rest = wk.toGo - len;
                    stack.push_back({node, a + spr * fr.range(0.6, 1.0), wEnd * (float)std::sqrt(f) * kw, wk.depth + 1, rest});
                    stack.push_back({node, a - spr * fr.range(0.6, 1.0), wEnd * (float)std::sqrt(1.0 - f) * kw, wk.depth + 1, rest});
                } else {
                    nodes[node].tip = true;
                }
            }
            // Bands: wide enough between neighbouring branches to join into one
            // plain (lobate, wetland), narrow fingers (bird's foot), a tapering
            // cusp (wave-dominated), or long islands between tidal channels.
            int nTips = 0;
            double amin = 1e9, amax = -1e9;
            for (const Node& nd : nodes)
                if (nd.tip) {
                    nTips++;
                    double aa = std::atan2(nd.y, nd.x);
                    amin = std::min(amin, aa);
                    amax = std::max(amax, aa);
                }
            double spread = std::max(amax - amin, 0.25);
            size_t n = nodes.size();
            std::vector<dvec3> P(n);
            std::vector<float> band(n), lev(n), uAt(n);
            for (size_t j = 0; j < n; j++) {
                const Node& nd = nodes[j];
                P[j] = glm::normalize(apex + (axis * nd.x + across * nd.y) / R);
                double rho = std::hypot(nd.x, nd.y);
                double spacing = rho * spread / std::max(nTips - 1, 1);
                double w = nd.w > 0.0f ? nd.w : nd.wIn;
                double B;
                switch (style) {
                case ST_BIRDSFOOT: B = 1.6 * w + 220.0 + 0.12 * spacing; break;
                case ST_CUSPATE:
                    B = 0.45 * L * std::tan(S.halfAngle) * std::pow(std::max(1.0 - rho / L, 0.0), 0.7) + 1.5 * w + 150.0;
                    break;
                case ST_TIDAL: B = std::max(0.38 * spacing, 1.2 * w + 150.0); break;
                case ST_WETLAND: B = std::max(0.7 * spacing, 3.0 * w + 300.0); break;
                default: B = std::max(0.62 * spacing, 2.5 * w + 200.0); break;
                }
                band[j] = (float)(B * (nd.tip ? S.tipBand : 1.0f));
                if (j == 0) {
                    lev[j] = levelApex;
                    uAt[j] = u0;
                } else {
                    int pj = nd.parent;
                    lev[j] = terrainLevels ? std::min(lev[pj] - 0.05f, macroAt(P[j]).x + 0.2f)
                                           : (float)lerpd(levelApex, levelFront, std::min(nd.pathLen / L, 1.0));
                    double len = angle(P[pj], P[j]) * R;
                    uAt[j] = uAt[pj] + (float)(len / std::max(0.5 * (nd.wIn + nd.w), 1.0));
                }
            }
            for (size_t j = 1; j < n; j++) {
                const Node& nd = nodes[j];
                int pj = nd.parent;
                RiverSeg s;
                s.p0 = P[pj];
                s.p1 = P[j];
                s.prev = pj == 0 ? prevP : P[nodes[pj].parent];
                s.next = nd.firstChild >= 0 ? P[nd.firstChild] : glm::normalize(s.p1 * 2.0 - s.p0);
                s.w0 = nd.wIn;
                s.w1 = nd.w;
                s.l0 = lev[pj];
                s.l1 = std::min(lev[j], lev[pj] - 0.01f);
                double len = angle(s.p0, s.p1) * R;
                s.s0 = s0 + (float)nodes[pj].pathLen;
                s.s1 = s0 + (float)nd.pathLen;
                s.u0 = uAt[pj];
                s.u1 = uAt[j];
                double wm = std::max(0.5 * (s.w0 + s.w1), 5.0);
                s.halfWaves = std::max(1, (int)std::lround(2.0 * len / std::max(12.0 * wm, 120.0)));
                s.winding = (float)(S.meanderK * fr.range(0.6, 1.1));
                s.side = fr.chance(0.5) ? 1.0f : -1.0f;
                s.kind = kind;
                s.band0 = band[pj];
                s.band1 = band[j];
                s.seed = (uint32_t)hashCombine(seed, (uint64_t)j);
                m->rivers.push_back(s);
            }
            return band[0];
        };
        // Great circle from p with initial direction dir (unit tangent), dist metres on.
        auto along = [&](const dvec3& p, const dvec3& dir, double dist) {
            double a = dist / R;
            return glm::normalize(p * std::cos(a) + dir * std::sin(a));
        };
        // Reshapes a river segment to run from its p0 to p1 (on its chord), with
        // the given end width, level and band; s, u and meanders follow.
        auto reshape = [&](RiverSeg& s, const dvec3& p1, const dvec3& next, float w1, float l1, float band1, double halfWavesPerM) {
            s.p1 = p1;
            s.next = next;
            s.w1 = w1;
            s.l1 = std::min(l1, s.l0 - 0.02f);
            s.band1 = band1;
            double L = angle(s.p0, p1) * R;
            s.halfWaves = std::max(1, (int)std::lround(halfWavesPerM * L));
            s.s1 = s.s0 + (float)L;
            s.u1 = s.u0 + (float)(L / std::max(0.5 * (s.w0 + s.w1), 1.0));
        };
        // Where each river reaching the sea or a lake really meets open water,
        // on the ground as rendered: the smoothed surface can put the shore
        // short of the last cell (even a reach or two upstream), or well beyond
        // it. (In parallel: this samples the full terrain height a lot.)
        struct Shore {
            int seg = -1;          // the reach where the river meets the water
            std::vector<int> drop; // reaches below it, under water
            double dist = -1.0;    // from that reach's start to the shore (m)
        };
        std::vector<Shore> shores(ends.size());
        js.parallelFor((int)ends.size(), [&](int k) {
            const PendingEnd& e = ends[k];
            if (e.wash || !(e.end <= END_DELTA_TIDAL || e.end == END_LAKE_DELTA || e.end == END_SALT_LAKE)) return;
            auto wetAt = [&](const dvec3& p) {
                double w;
                double hh = m->height(p, &w, 100.0f, 99, false);
                return hh < w - 0.5;
            };
            // A kilometre of water along dir from p (not a pond in low ground).
            auto openWater = [&](const dvec3& p, const dvec3& dir) {
                for (int i = 0; i < 5; i++)
                    if (!wetAt(along(p, dir, i * 250.0))) return false;
                return true;
            };
            Shore& sh = shores[k];
            sh.seg = e.seg;
            if (e.end != END_ESTUARY) {
                std::vector<int> chain{e.seg};
                for (int x = e.c, n = 0; n < 3; n++) {
                    int u = mainUpAt[x];
                    if (u < 0 || riverAt[u] < 0) break;
                    chain.insert(chain.begin(), riverAt[u]);
                    x = u;
                }
                for (size_t j = 1; j < chain.size(); j++) {
                    const RiverSeg& r = m->rivers[chain[j]];
                    if (openWater(r.p0, tangentOf(r.p0, r.p1 - r.p0))) {
                        sh.seg = chain[j - 1];
                        sh.drop.assign(chain.begin() + j, chain.end());
                        break;
                    }
                }
            }
            const RiverSeg& ss = m->rivers[sh.seg];
            dvec3 T0 = tangentOf(ss.p0, ss.p1 - ss.p0);
            double segL = angle(ss.p0, ss.p1) * R;
            int run = 0;
            for (double d = 0.0; d <= segL + 60000.0; d += 250.0) {
                run = wetAt(along(ss.p0, T0, d)) ? run + 1 : 0;
                if (run == 5) {
                    sh.dist = d - 1000.0;
                    break;
                }
            }
        });
        for (const PendingEnd& e : ends) {
            const RiverSeg ms = m->rivers[e.seg]; // a copy: rivers grows below
            if (e.wash) {
                m->mouths.push_back({e.end, ms.p1, tangentOf(ms.p1, ms.p1 - ms.p0), ms.w1, 0.0f});
                continue;
            }
            dvec3 T = tangentOf(ms.p1, ms.p1 - ms.p0);
            Rng er(ms.seed ^ 0x51d7ull);
            bool sea = e.end <= END_DELTA_TIDAL;
            bool lakeEnd = e.end == END_LAKE_DELTA || e.end == END_SALT_LAKE;
            if (sea || lakeEnd) {
                const Shore& sh = shores[&e - ends.data()];
                int segIdx = sh.seg;
                for (int j : sh.drop) m->rivers[j].kind = -1;
                const RiverSeg ss = m->rivers[segIdx];
                dvec3 T0 = tangentOf(ss.p0, ss.p1 - ss.p0);
                double segL = angle(ss.p0, ss.p1) * R;
                double hwPerM = ss.halfWaves / std::max(segL, 1.0);
                double dC = sh.dist;
                if (dC < 0.0) continue; // (no shore found: leave it be)
                // Bigger rivers carrying more sediment build bigger deltas.
                double L = 600.0 * (ss.w1 / wScale) * (0.6 + 0.25 * std::log10(1.0 + e.sed));
                L = std::clamp(L, 2500.0, 160000.0);
                if (lakeEnd) L = std::min(L * 0.6, std::max(0.35 * e.maxLen, 2000.0));
                if (e.end == END_ESTUARY) {
                    // Make sure it opens into the sea.
                    if (dC + 1500.0 > segL) {
                        RiverSeg& s = m->rivers[segIdx];
                        reshape(s, along(ss.p0, T0, dC + 1500.0), along(ss.p0, T0, dC + 6000.0), ss.w1, e.level, 0.0f, hwPerM);
                    }
                    m->mouths.push_back({END_ESTUARY, along(ss.p0, T0, dC), T0, ss.w1, 25.0f * ss.w1});
                    continue;
                }
                // The apex sits ~30% of the delta inland; the plain begins upstream of it.
                double dA = std::max(dC - 0.3 * L, 0.3 * dC);
                dvec3 apex = along(ss.p0, T0, dA);
                dvec3 axis = tangentOf(apex, apex - ss.p0);
                int style = lakeEnd ? ST_LAKE
                                    : (e.end == END_DELTA_BIRDSFOOT ? ST_BIRDSFOOT
                                                                     : (e.end == END_DELTA_CUSPATE ? ST_CUSPATE
                                                                                                   : (e.end == END_DELTA_TIDAL ? ST_TIDAL : ST_LOBATE)));
                float levApex = std::min(e.level + 0.5f, ss.l0 - 0.05f);
                float sApex = ss.s0 + (float)dA, uApex = ss.u0 + (float)(dA / std::max(0.5 * (ss.w0 + ss.w1), 1.0));
                double dM = dA - 0.35 * L;
                bool split = dM > 2000.0;
                dvec3 M = split ? along(ss.p0, T0, dM) : ss.p0;
                float bApex = buildFan(apex, axis, L, ss.w1, levApex, e.level, false, RIVER_DELTA, style,
                                       hashCombine(ss.seed, 0xde17aull), uApex, sApex, M);
                float levM = (float)lerpd(ss.l0, levApex, split ? dM / dA : 0.0);
                RiverSeg& s = m->rivers[segIdx];
                if (split) {
                    // The upper course stays an ordinary river; its last stretch
                    // crosses the delta plain.
                    reshape(s, M, apex, ss.w1, levM, 0.0f, hwPerM);
                    RiverSeg low = s;
                    low.p0 = M;
                    low.prev = ss.p0;
                    low.w0 = ss.w1;
                    low.l0 = levM;
                    low.s0 = s.s1;
                    low.u0 = s.u1;
                    low.side = s.side * ((s.halfWaves & 1) ? -1.0f : 1.0f);
                    low.band0 = 0.0f;
                    low.kind = RIVER_DELTA;
                    low.seed = (uint32_t)hashCombine(ss.seed, 0x10full);
                    reshape(low, apex, along(apex, axis, 0.2 * L), ss.w1, levApex, bApex, hwPerM);
                    m->rivers.push_back(low);
                } else {
                    s.kind = RIVER_DELTA;
                    reshape(s, apex, along(apex, axis, 0.2 * L), ss.w1, levApex, bApex, hwPerM);
                }
                m->mouths.push_back({e.end, apex, axis, ss.w1, (float)L});
            } else if (e.end == END_INLAND_DELTA) {
                // Spreads over the flat into marsh and pools, and evaporates.
                double L = std::clamp(250.0 * e.peakW, 4000.0, 120000.0);
                double tApex = 0.55;
                dvec3 apex = glm::normalize(ms.p0 + (ms.p1 - ms.p0) * tApex);
                dvec3 axis = tangentOf(apex, ms.p1 - ms.p0);
                float levApex = (float)lerpd(ms.l0, ms.l1, tApex);
                float uApex = (float)lerpd(ms.u0, ms.u1, tApex), sApex = (float)lerpd(ms.s0, ms.s1, tApex);
                float bApex = buildFan(apex, axis, L, ms.w1, levApex, levApex, true, RIVER_WETLAND, ST_WETLAND,
                                       hashCombine(ms.seed, 0x1a1dull), uApex, sApex, ms.p0);
                double segL = angle(ms.p0, ms.p1) * R;
                reshape(m->rivers[e.seg], apex, along(apex, axis, 0.2 * L), ms.w1, levApex, bApex, ms.halfWaves / std::max(segL, 1.0));
                m->mouths.push_back({e.end, apex, axis, ms.w1, (float)L});
            } else {
                // Dries up (or runs out onto a salt pan): the water narrows away,
                // and below a river that dried up a dry wash carries on.
                m->rivers[e.seg].w1 = std::min(ms.w1, 0.3f * ms.w0);
                m->mouths.push_back({e.end, ms.p1, T, ms.w0, 0.0f});
                if (e.end != END_DRIES_UP) continue;
                int K = er.irange(3, 7);
                std::vector<int> chain;
                int x = e.r;
                while ((int)chain.size() <= K && x >= 0 && landAt[x] && riverAt[x] < 0) {
                    chain.push_back(x);
                    x = recv[x];
                }
                if (chain.size() < 2) continue;
                float ww = 1.3f * ms.w0, u = ms.u1, s = ms.s1;
                int nSeg = (int)chain.size() - 1;
                for (int i = 0; i < nSeg; i++) {
                    RiverSeg ws;
                    ws.p0 = cellDir(chain[i]);
                    ws.p1 = cellDir(chain[i + 1]);
                    ws.prev = i > 0 ? cellDir(chain[i - 1]) : ms.p0;
                    ws.next = i + 2 < (int)chain.size() ? cellDir(chain[i + 2]) : glm::normalize(ws.p1 * 2.0 - ws.p0);
                    ws.w0 = ww * (1.0f - (float)i / nSeg);
                    ws.w1 = ww * (1.0f - (float)(i + 1) / nSeg);
                    // Levels on from the river's, following the ground down.
                    ws.l0 = i == 0 ? m->rivers[e.seg].l1 : m->rivers.back().l1;
                    ws.l1 = std::min(ws.l0 - 0.05f, macroAt(ws.p1).x);
                    double len = angle(ws.p0, ws.p1) * R;
                    ws.s0 = s;
                    ws.s1 = s + (float)len;
                    ws.u0 = u;
                    ws.u1 = u + (float)(len / std::max(0.5 * (ws.w0 + ws.w1), 1.0));
                    s = ws.s1;
                    u = ws.u1;
                    double wm = std::max(0.5 * (ws.w0 + ws.w1), 5.0);
                    ws.halfWaves = std::max(1, (int)std::lround(2.0 * len / std::max(12.0 * wm, 120.0)));
                    ws.winding = 0.6f;
                    ws.side = er.chance(0.5) ? 1.0f : -1.0f;
                    ws.kind = RIVER_DRY;
                    ws.seed = (uint32_t)hashCombine(ms.seed, (uint64_t)(i + 77));
                    m->rivers.push_back(ws);
                }
            }
        }
    }

    // Drop the reaches that ended up under water.
    m->rivers.erase(std::remove_if(m->rivers.begin(), m->rivers.end(), [](const RiverSeg& r) { return r.kind < 0; }), m->rivers.end());

    JobSystem::get().parallelFor((int)m->rivers.size(), [&](int i) {
        RiverSeg& r = m->rivers[i];
        r.meander = RiverBends(r, std::acos(std::clamp(glm::dot(r.p0, r.p1), -1.0, 1.0)) * b.radius).far;
    });
    fitRiverLevels(*m);

    // ---------------- River bins ----------------
    m->bins.assign((size_t)6 * PlanetMacro::NB * PlanetMacro::NB, {});
    for (uint32_t si = 0; si < m->rivers.size(); si++) {
        const RiverSeg& r = m->rivers[si];
        for (int f = 0; f < 6; f++) {
            const CubeFace& cf = cubeFace(f);
            double n0 = glm::dot(r.p0, cf.n), n1 = glm::dot(r.p1, cf.n);
            if (n0 < 0.3 || n1 < 0.3) continue;
            auto proj = [&](const dvec3& p, double& a, double& bb) {
                a = std::atan(glm::dot(p, cf.t) / glm::dot(p, cf.n)) * 4.0 / units::PI;
                bb = std::atan(glm::dot(p, cf.b) / glm::dot(p, cf.n)) * 4.0 / units::PI;
            };
            double a0, b0, a1, b1;
            proj(r.p0, a0, b0);
            proj(r.p1, a1, b1);
            double mg = 3.0 / N;
            double lo = -1.2, hi = 1.2;
            if (std::max(a0, a1) < lo || std::min(a0, a1) > hi || std::max(b0, b1) < lo || std::min(b0, b1) > hi) continue;
            auto bin = [&](double v) { return std::clamp((int)std::floor((v - lo) / (hi - lo) * PlanetMacro::NB), 0, PlanetMacro::NB - 1); };
            int x0 = bin(std::min(a0, a1) - mg), x1 = bin(std::max(a0, a1) + mg);
            int y0 = bin(std::min(b0, b1) - mg), y1 = bin(std::max(b0, b1) + mg);
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++) m->bins[(size_t)f * PlanetMacro::NB * PlanetMacro::NB + y * PlanetMacro::NB + x].push_back(si);
        }
    }

    // The relief as the weather sees it.
    {
        const int E = PlanetMacro::ELEV_N;
        auto cubeDirGL = [](int face, double s, double t) {
            switch (face) {
            case 0: return dvec3(1, -t, -s);
            case 1: return dvec3(-1, -t, s);
            case 2: return dvec3(s, 1, t);
            case 3: return dvec3(s, -1, -t);
            case 4: return dvec3(s, -t, 1);
            default: return dvec3(-s, -t, -1);
            }
        };
        m->reliefCube.resize((size_t)6 * E * E);
        m->seaCube.assign((size_t)6 * E * E, vec2(0.0f));
        int kCoarse = std::min(m->kMacro + 3, sh::NOCT);
        JobSystem::get().parallelFor(6 * E, [&](int row) {
            int f = row / E, y = row % E;
            for (int x = 0; x < E; x++) {
                double mean = 0.0, top = -1e9, wet = 0.0;
                for (int sy = 0; sy < 2; sy++)
                    for (int sx = 0; sx < 2; sx++) {
                        dvec3 d = glm::normalize(cubeDirGL(f, (x + (sx + 0.5) / 2.0) / E * 2.0 - 1.0, (y + (sy + 0.5) / 2.0) / E * 2.0 - 1.0));
                        double w;
                        double h = m->height(d, &w, 0.0f, kCoarse, false);
                        if (sp.liquid != 0 && w > h) wet += 0.25;
                        h = std::max(h, w);
                        mean += h * 0.25;
                        top = std::max(top, h);
                    }
                vec4 m0, m1;
                m->sample(glm::normalize(cubeDirGL(f, (x + 0.5) / E * 2.0 - 1.0, (y + 0.5) / E * 2.0 - 1.0)), m0, m1);
                m->reliefCube[((size_t)f * E + y) * E + x] = vec4((float)mean, m1.y, m1.x, (float)(top - mean));
                // (Lakes are a little warmer than the air over the year. All that
                // shows of water under freezing is its ice.)
                float tw = m1.x + (mean > 5.0 ? 1.0f : 0.0f);
                m->seaCube[((size_t)f * E + y) * E + x] = vec2((float)wet, sp.liquid == 1 ? std::max(tw, -1.8f) : tw);
            }
        });
        // The level of the land around: rings of samples out to ~100 km (on
        // directions, so that nothing shows at the edges of the faces).
        std::vector<float> out((size_t)6 * E * E);
        double ringA = std::max(45000.0 / b.radius, 1.2 * units::PI * 0.5 / E);
        JobSystem::get().parallelFor(6 * E, [&](int row) {
            int f = row / E, y = row % E;
            for (int x = 0; x < E; x++) {
                dvec3 d = glm::normalize(cubeDirGL(f, (x + 0.5) / E * 2.0 - 1.0, (y + 0.5) / E * 2.0 - 1.0));
                dvec3 e1 = glm::normalize(glm::cross(std::abs(d.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), d)), e2 = glm::cross(d, e1);
                vec4 c = m->relief(d);
                double sum = c.x * 2.0, wsum = 2.0;
                for (int ring = 1; ring <= 2; ring++)
                    for (int k = 0; k < 8; k++) {
                        double a = (k + 0.5 * ring) * units::PI / 4.0, r = ringA * ring, w = ring == 1 ? 1.0 : 0.6;
                        sum += w * m->relief(glm::normalize(d + (e1 * std::cos(a) + e2 * std::sin(a)) * r)).x;
                        wsum += w;
                    }
                double level = sum / wsum;
                // (Dry air has farther to rise; at sea it is always damp.)
                double dry = c.x > 1.0f ? smoothstepd(0.55, 0.1, c.y) : 0.0;
                out[((size_t)f * E + y) * E + x] = (float)(level + 1300.0 * dry);
            }
        });
        m->elevCube = std::move(out);
        m->elevMax = *std::max_element(m->elevCube.begin(), m->elevCube.end());
    }

    if (const char* dir = getenv("MACRO_DUMP")) {
        void dumpPlanetMacro(const PlanetMacro& m, const std::string& prefix);
        dumpPlanetMacro(*m, std::string(dir) + "/" + std::to_string(b.id % 100000));
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    LOGI("planet %s: macro %dx%dx6 in %.0f ms, %zu river segments, height %.0f..%.0f m", b.name.c_str(), N, N, ms,
         m->rivers.size(), m->minH, m->maxH);
    return m;
}

#include <stb/stb_image_write.h>
#include <string>

// Debug aid: equirectangular images of the macro fields (MACRO_DUMP=dir).
void dumpPlanetMacro(const PlanetMacro& m, const std::string& prefix) {
    const int W = 1024, H = 512;
    std::vector<uint8_t> elev(W * H * 3), moist(W * H * 3), temp(W * H * 3), riv(W * H * 3);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            double lat = (0.5 - (y + 0.5) / H) * units::PI, lon = ((x + 0.5) / W) * units::TAU - units::PI;
            dvec3 d(std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat));
            vec4 a, b, c2;
            m.sample(d, a, b, c2);
            size_t i = ((size_t)y * W + x) * 3;
            float h = a.x;
            vec3 ce = h < 0 ? glm::mix(vec3(0, 0, 0.25f), vec3(0.2f, 0.4f, 0.9f), glm::clamp(1.0f + h / 5000.0f, 0.0f, 1.0f))
                            : glm::mix(vec3(0.1f, 0.5f, 0.1f), vec3(1.0f), glm::clamp(h / 5000.0f, 0.0f, 1.0f));
            if (a.z > 0.5f) ce = vec3(0.3f, 0.7f, 1.0f);
            ce = glm::mix(ce, a.z > 0.5f ? vec3(0.2f, 0.9f, 0.8f) : vec3(1.0f), glm::clamp(c2.x * 1.5f - 0.3f, 0.0f, 1.0f)); // salt
            ce = glm::mix(ce, vec3(0.0f, 0.25f, 0.1f), glm::clamp(c2.y, 0.0f, 1.0f));                                     // marsh
            ce = glm::mix(ce, vec3(0.8f, 0.2f, 0.8f), glm::clamp(c2.z, 0.0f, 1.0f) * 0.5f);                                // karst
            vec3 cm = glm::mix(vec3(0.8f, 0.5f, 0.2f), vec3(0.1f, 0.4f, 1.0f), glm::clamp(b.y, 0.0f, 1.0f));
            vec3 ct = glm::mix(vec3(0.1f, 0.2f, 1.0f), vec3(1.0f, 0.2f, 0.05f), glm::clamp((b.x + 30.0f) / 70.0f, 0.0f, 1.0f));
            vec3 cr = vec3(a.w, a.w, a.w);
            if (h < 0) cr = vec3(0, 0, 0.3f);
            auto put = [&](std::vector<uint8_t>& img, vec3 c) {
                img[i] = (uint8_t)(glm::clamp(c.r, 0.0f, 1.0f) * 255);
                img[i + 1] = (uint8_t)(glm::clamp(c.g, 0.0f, 1.0f) * 255);
                img[i + 2] = (uint8_t)(glm::clamp(c.b, 0.0f, 1.0f) * 255);
            };
            put(elev, ce);
            put(moist, cm);
            put(temp, ct);
            put(riv, cr);
        }
    stbi_write_png((prefix + "_elev.png").c_str(), W, H, 3, elev.data(), W * 3);
    stbi_write_png((prefix + "_moist.png").c_str(), W, H, 3, moist.data(), W * 3);
    stbi_write_png((prefix + "_temp.png").c_str(), W, H, 3, temp.data(), W * 3);
    stbi_write_png((prefix + "_flow.png").c_str(), W, H, 3, riv.data(), W * 3);
}
