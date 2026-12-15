#include "planet/macro.h"
#include "core/rng.h"
#include "core/jobs.h"
#include "core/log.h"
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
    s.type = (int)b.type;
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
        if (s.craterDensity > 0.0f) f.h += sh::craterHeight(o, shape, 3, shape.kMacro, 0.0f).x;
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
    int f;
    double a, b;
    sphereToCube(dir, f, a, b);
    double x = (a + 1.0) * 0.5 * N - 0.5, y = (b + 1.0) * 0.5 * N - 0.5;
    int ix = (int)std::floor(x), iy = (int)std::floor(y);
    double fx = x - ix, fy = y - iy;
    auto bspline = [](double t, double w[4]) {
        double t2 = t * t, t3 = t2 * t;
        w[0] = (1 - 3 * t + 3 * t2 - t3) / 6.0;
        w[1] = (4 - 6 * t2 + 3 * t3) / 6.0;
        w[2] = (1 + 3 * t + 3 * t2 - 3 * t3) / 6.0;
        w[3] = t3 / 6.0;
    };
    double wx[4], wy[4];
    bspline(fx, wx);
    bspline(fy, wy);
    dvec4 s0(0), s1(0);
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++) {
            int xx = std::clamp(ix - 1 + i, -PAD, N + PAD - 1), yy = std::clamp(iy - 1 + j, -PAD, N + PAD - 1);
            size_t k = idx(f, xx, yy) * 4;
            double w = wx[i] * wy[j];
            s0 += w * dvec4(d0[k], d0[k + 1], d0[k + 2], d0[k + 3]);
            s1 += w * dvec4(d1[k], d1[k + 1], d1[k + 2], d1[k + 3]);
        }
    o0 = vec4(s0);
    o1 = vec4(s1);
}

double PlanetMacro::height(const dvec3& dir, double* water, float texelM, int kLimit, bool withRivers) const {
    vec4 m0, m1;
    sample(dir, m0, m1);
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
        for (const GpuRiverSeg& s : riverCache) river = sh::riverNearest(river, q, vec3(dir), s.a, s.b, s.lv, shape.radius);
    }
    float valley = sh::riverValley(river);

    float sand = (shape.type == 5 || shape.type == 11) ? std::clamp(m1.w * 1.5f - 0.2f, 0.0f, 1.0f) : 0.0f;
    vec4 rel = sh::surfaceRelief(o, shape, m0.x, m1.z, m1.y, sand, kEnd, texelM, valley);
    float h = m0.x + rel.x;
    if (shape.craterDensity > 0) h += sh::craterHeight(o, shape, shape.kMacro, kEnd, texelM).x;
    float w = hasSea ? 0.0f : -1e6f;
    if (m0.z > 0.5f) w = std::max(w, m0.y);
    vec3 carved = sh::riverCarve(h, w, m0.x, river, rel.w, hasSea);
    if (water) *water = carved.y > -1e5f ? carved.y : -1e9;
    return carved.x;
}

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
    // Drop rivers too thin to be resolved by this chunk.
    double minW = texelM * 0.35;
    std::vector<uint32_t> keep;
    for (uint32_t s : cand)
        if (std::max(rivers[s].w0, rivers[s].w1) >= minW) keep.push_back(s);
    std::sort(keep.begin(), keep.end(), [&](uint32_t a, uint32_t b) { return rivers[a].w1 > rivers[b].w1; });
    if (keep.size() > 300) keep.resize(300);

    // Chunk bounds as a cap: centre c, angular radius.
    dvec3 corner = cubeToSphere(face, a0, b0);
    double capR = std::acos(std::clamp(glm::dot(corner, c), -1.0, 1.0)) * 1.05;
    for (uint32_t si : keep) {
        const RiverSeg& r = rivers[si];
        double segLen = std::acos(std::clamp(glm::dot(r.p0, r.p1), -1.0, 1.0)) * radius;
        // Everything a channel influences: its valley (half width + max(4w, 400 m))
        // and its banks (up to 1.5 km), so neighbouring chunks agree.
        double reach = (std::max(r.w0, r.w1) * 5.0 + 1600.0) / radius;
        // Quick reject using the segment's bounding cap.
        dvec3 mid = glm::normalize(r.p0 + r.p1);
        double dm = std::acos(std::clamp(glm::dot(mid, c), -1.0, 1.0));
        if (dm > capR + segLen / radius * 0.75 + reach) continue;
        double chunkSize = subdivChunk > 0.0 ? subdivChunk : capR * 2.0 * radius;
        // Meanders: whole half-waves per segment (zero offset at both ends, so
        // tributaries meet the main river), across the local direction of the
        // path; faded out where this chunk cannot resolve them.
        double lambda = 2.0 * segLen / std::max(r.halfWaves, 1);
        double fade = texelM > 0.0 ? std::clamp((lambda / texelM - 4.0) / 6.0, 0.0, 1.0) : 1.0;
        int nsub = (int)std::clamp(std::max(segLen / std::max(chunkSize * 0.2, texelM * 3.0), fade > 0.0 ? r.halfWaves * 6.0 : 0.0), 1.0, 600.0);
        Rng rr(r.seed);
        double modPh = rr.range(0.0, 6.2831853);
        double amp = r.meander * fade / radius;
        auto curve = [&](double t) {
            // Catmull-Rom through prev, p0, p1, next.
            double t2 = t * t, t3 = t2 * t;
            dvec3 p = 0.5 * ((2.0 * r.p0) + (-r.prev + r.p1) * t + (2.0 * r.prev - 5.0 * r.p0 + 4.0 * r.p1 - r.next) * t2 +
                             (-r.prev + 3.0 * r.p0 - 3.0 * r.p1 + r.next) * t3);
            if (amp > 0.0) {
                dvec3 tan = 0.5 * ((-r.prev + r.p1) + 2.0 * (2.0 * r.prev - 5.0 * r.p0 + 4.0 * r.p1 - r.next) * t +
                                   3.0 * (-r.prev + 3.0 * r.p0 - 3.0 * r.p1 + r.next) * t2);
                dvec3 across = glm::normalize(glm::cross(p, tan) + dvec3(1e-12));
                double n = r.halfWaves;
                double wave = std::sin(units::PI * n * t) + 0.22 * std::sin(2.0 * units::PI * n * t);
                double envelope = 0.75 + 0.35 * std::sin(units::PI * t * n * 0.37 + modPh);
                p += across * (amp * r.side * wave * envelope);
            }
            return glm::normalize(p);
        };
        // Width varies along the river (continuous across segments: keyed on the
        // distance in channel widths).
        auto widthAt = [&](double t) {
            double w = lerpd(r.w0, r.w1, t);
            double u = lerpd(r.u0, r.u1, t);
            return (float)(w * (1.0 + 0.18 * std::sin(u / 7.0) + 0.08 * std::sin(u / 2.3 + 1.7)));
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
                g.lv = vec4((float)lerpd(r.l0, r.l1, t0), (float)lerpd(r.l0, r.l1, t), (float)lerpd(r.u0, r.u1, t0),
                            (float)lerpd(r.u0, r.u1, t));
                out.push_back(g);
                if (out.size() >= 6000) return;
            }
            prevP = p;
        }
    }
}

float PlanetMacro::weatherGround(const dvec3& d) const {
    if (elevCube.empty()) return 0.0f;
    // GL cube map face selection, matching how the shaders sample it.
    dvec3 a = glm::abs(d);
    int face;
    double s, t, ma;
    if (a.x >= a.y && a.x >= a.z) { face = d.x > 0 ? 0 : 1; ma = a.x; s = d.x > 0 ? -d.z : d.z; t = -d.y; }
    else if (a.y >= a.z) { face = d.y > 0 ? 2 : 3; ma = a.y; s = d.x; t = d.y > 0 ? d.z : -d.z; }
    else { face = d.z > 0 ? 4 : 5; ma = a.z; s = d.z > 0 ? d.x : -d.x; t = -d.y; }
    const int E = ELEV_N;
    int x = std::clamp((int)((s / ma * 0.5 + 0.5) * E), 0, E - 1), y = std::clamp((int)((t / ma * 0.5 + 0.5) * E), 0, E - 1);
    return elevCube[((size_t)face * E + y) * E + x];
}

std::shared_ptr<PlanetMacro> generatePlanetMacro(const Body& b, const std::atomic<bool>* cancel) {
    auto t0 = std::chrono::steady_clock::now();
    auto m = std::make_shared<PlanetMacro>();
    const SurfaceParams& sp = b.surf;
    bool liquid = sp.liquid == 1 || sp.liquid == 2;
    m->hydrology = isRocky(b.type) && (liquid || sp.erosion > 0.25f);
    int N = m->hydrology ? 384 : 256;
    m->N = N;
    m->S = N + 2 * PlanetMacro::PAD;
    m->kMacro = 7;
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
    auto computeTemp = [&]() {
        js.parallelFor(6 * N, [&](int row) {
            int f = row / N, y = row % N;
            for (int x = 0; x < N; x++) {
                int i = grid.id(f, x, y);
                dvec3 d = grid.dir(f, x, y);
                double s2 = d.z * d.z;
                double t = sp.meanTempC + sp.tempRangeC * (0.3 - 0.9 * s2);
                t -= 6.5e-3 * std::max(h[i], 0.0f);
                temp[i] = (float)t;
            }
        });
    };
    computeTemp();
    bool hasOcean = sp.liquid != 0 && sp.waterFraction > 0;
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
                            break;
                        }
                        barrier = std::max(barrier, (double)h[j]);
                    }
                    wind += got / 3.0;
                }
                double nearSea = std::exp(-coast[i] / 9.0e5);
                double band = 0.62 + 0.38 * std::cos(lat * 6.0);
                band *= 1.0 - 0.35 * smoothstepd(60.0, 85.0, alat);
                sh::computeOctaves(d, o);
                double n = fbmO(o, 2, 5, gen.seed + 500) * 0.18;
                double mm = std::clamp((0.18 + 0.82 * std::max(wind, nearSea)) * (0.3 + 0.7 * band) * sp.rainfall + n, 0.0, 1.0);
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
    std::vector<int> recv(C, -1);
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
        auto accumulate = [&]() {
            std::fill(flow.begin(), flow.end(), 0.0f);
            for (int k = (int)order.size() - 1; k >= 0; k--) {
                int c = order[k];
                // Runoff only where it is wet enough; on the way some water is lost
                // to evaporation and seepage, more in dry country, so rivers from
                // wet uplands dwindle across deserts unless they are large.
                flow[c] += 0.02f + 1.4f * std::pow(std::max(moist[c] - 0.18f, 0.0f), 1.3f);
                if (recv[c] >= 0) flow[recv[c]] += flow[c] * (1.0f - 0.015f * (1.0f - moist[c]));
            }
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
        flood();
        accumulate();
        for (int i = 0; i < C; i++) sediment[i] = std::clamp((h0[i] - h[i]) / 300.0f, 0.0f, 1.0f);
        computeTemp();

        // Lakes in filled depressions, rivers along high-flow paths.
        float maxFlow = 1;
        for (float x : flow) maxFlow = std::max(maxFlow, x);
        for (int i = 0; i < C; i++) {
            float depth = fill[i] - h[i];
            if (hasOcean && h[i] <= 0) {
                water[i] = 0.0f;
                continue;
            }
            // A lake needs a wet climate or a big inflow; dry basins stay dry.
            if (liquid && depth > 2.0f && (moist[i] > 0.3f || flow[i] > 80.0f) && temp[i] > -15.0f) {
                lake[i] = 1.0f;
                water[i] = fill[i];
            } else {
                water[i] = fill[i];
            }
        }
        float riverThresh = 28.0f;
        std::vector<int> riverIdx(C, -1);
        std::vector<int> mainUp(C, -1);
        std::vector<float> upFlow(C, 0.0f);
        for (int c = 0; c < C; c++) {
            int r = recv[c];
            if (r >= 0 && flow[c] > upFlow[r]) {
                upFlow[r] = flow[c];
                mainUp[r] = c;
            }
        }
        for (int c = 0; c < C; c++) {
            if (flow[c] < riverThresh || h[c] <= 0 || lake[c] > 0 || recv[c] < 0) continue;
            int r = recv[c];
            RiverSeg s;
            s.p0 = grid.dir(c / (N * N), c % N, (c / N) % N);
            s.p1 = grid.dir(r / (N * N), r % N, (r / N) % N);
            int up = mainUp[c];
            s.prev = up >= 0 ? grid.dir(up / (N * N), up % N, (up / N) % N) : s.p0 * 2.0 - s.p1;
            int rr = recv[r];
            s.next = rr >= 0 ? grid.dir(rr / (N * N), rr % N, (rr / N) % N) : s.p1 * 2.0 - s.p0;
            float wScale = sp.liquid == 2 ? 4.0f : 5.0f;
            s.w0 = wScale * std::sqrt(flow[c]);
            s.w1 = wScale * std::sqrt(std::max(flow[r], flow[c]));
            // Levels from the depression-filled surface, which strictly decreases
            // downstream (the terrain itself can dip in a hollow on the way).
            bool intoSea = hasOcean && h[r] <= 0;
            s.l1 = intoSea ? 0.0f : (lake[r] > 0 ? water[r] : std::max(fill[r], 0.0f));
            s.l0 = std::max(std::max(fill[c], 0.0f), s.l1 + 0.02f);
            if (!liquid) s.l0 = s.l1 = -1e6f; // dry channels
            s.seed = (uint32_t)hashCombine(gen.seed, (uint64_t)c);
            riverIdx[c] = (int)m->rivers.size();
            m->rivers.push_back(s);
            for (int k = 0; k < 8; k++) (void)k;
        }
        // Along each river: distance from the source, meanders, and the estuary.
        {
            double R = b.radius;
            auto segLen = [&](const RiverSeg& s) { return std::acos(std::clamp(glm::dot(s.p0, s.p1), -1.0, 1.0)) * R; };
            // Distance to the sea, outlets first (flood order), for estuaries.
            std::vector<float> toMouth(m->rivers.size(), -1.0f);
            for (int c : order) {
                int si = riverIdx[c];
                if (si < 0) continue;
                int r = recv[c];
                float down = (r >= 0 && riverIdx[r] >= 0) ? toMouth[riverIdx[r]] : ((hasOcean && r >= 0 && h[r] <= 0) ? 0.0f : -1.0f);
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
                double w = 0.5 * (s.w0 + s.w1);
                double lambda = std::max(12.0 * w, 120.0);
                s.halfWaves = std::max(1, (int)std::lround(2.0 * L / lambda));
                double slope = liquid ? std::max(s.l0 - s.l1, 0.0f) / std::max(L, 1.0) : 1e-3;
                Rng mr(s.seed ^ 0x3ea7ull);
                double sinuosity = std::clamp(1.0 - std::log10(std::max(slope, 1e-6) * 1e4) * 0.35, 0.15, 1.2);
                s.meander = (float)(w * (1.2 + 1.6 * mr.uniform()) * sinuosity);
                // Keep the bend direction going across segment ends.
                s.side = u ? u->side * ((u->halfWaves & 1) ? -1.0f : 1.0f) : (mr.uniform() < 0.5 ? -1.0f : 1.0f);
                // Estuary: the channel widens into a funnel over its last ~25 widths.
                float tm = toMouth[si];
                if (tm >= 0.0f && liquid) {
                    float L0 = tm, L1 = std::max(tm - (float)L, 0.0f);
                    s.w0 *= 1.0f + 2.5f * std::exp(-L0 / (25.0f * s.w0));
                    s.w1 *= 1.0f + 2.5f * std::exp(-L1 / (25.0f * s.w1));
                }
                s.u1 = s.u0 + (float)(L / std::max(0.5 * (s.w0 + s.w1), 1.0));
            }
        }
    } else {
        for (int i = 0; i < C; i++) water[i] = (sp.liquid != 0 && h[i] <= 0) ? 0.0f : -1e6f;
    }
    if (sp.liquid == 3)
        for (int i = 0; i < C; i++) water[i] = h[i] <= 0 ? 0.0f : -1e6f;

    // ---------------- Pack into padded maps ----------------
    int S = m->S;
    m->d0.assign((size_t)6 * S * S * 4, 0.0f);
    m->d1.assign((size_t)6 * S * S * 4, 0.0f);
    float maxFlow = 1;
    for (float x : flow) maxFlow = std::max(maxFlow, x);
    auto put = [&](int f, int x, int y, int i) {
        size_t k = m->idx(f, x, y) * 4;
        m->d0[k + 0] = h[i];
        m->d0[k + 1] = water[i];
        m->d0[k + 2] = lake[i];
        m->d0[k + 3] = std::log1p(flow[i]) / std::log1p(maxFlow);
        float extra = F[i].extra;
        if (earthlike) extra = sediment[i];
        m->d1[k + 0] = temp[i];
        m->d1[k + 1] = moist[i];
        m->d1[k + 2] = F[i].rough;
        m->d1[k + 3] = extra;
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

    // Smoothed highland map for the weather (cloud bases over high ground).
    {
        const int E = PlanetMacro::ELEV_N;
        std::vector<float> raw((size_t)6 * E * E);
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
        int kCoarse = std::min(m->kMacro + 3, sh::NOCT);
        JobSystem::get().parallelFor(6 * E, [&](int row) {
            int f = row / E, y = row % E;
            for (int x = 0; x < E; x++) {
                // Highest of 4x4 samples, so peaks narrower than a texel count.
                double hmax = 0.0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++) {
                        dvec3 d = glm::normalize(cubeDirGL(f, (x + (sx + 0.5) / 4.0) / E * 2.0 - 1.0, (y + (sy + 0.5) / 4.0) / E * 2.0 - 1.0));
                        double w;
                        double h = m->height(d, &w, 0.0f, kCoarse, false);
                        hmax = std::max({hmax, h, w});
                    }
                raw[((size_t)f * E + y) * E + x] = (float)hmax;
            }
        });
        // Max over 3x3 then a 3x3 box blur (within each face).
        auto at = [&](std::vector<float>& v, int f, int x, int y) -> float& {
            return v[((size_t)f * E + std::clamp(y, 0, E - 1)) * E + std::clamp(x, 0, E - 1)];
        };
        std::vector<float> mx(raw.size()), out(raw.size());
        for (int f = 0; f < 6; f++)
            for (int y = 0; y < E; y++)
                for (int x = 0; x < E; x++) {
                    float v = 0;
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++) v = std::max(v, at(raw, f, x + dx, y + dy));
                    at(mx, f, x, y) = v;
                }
        for (int f = 0; f < 6; f++)
            for (int y = 0; y < E; y++)
                for (int x = 0; x < E; x++) {
                    float s = 0;
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++) s += at(mx, f, x + dx, y + dy);
                    at(out, f, x, y) = s / 9.0f;
                }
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
            vec4 a, b;
            m.sample(d, a, b);
            size_t i = ((size_t)y * W + x) * 3;
            float h = a.x;
            vec3 ce = h < 0 ? glm::mix(vec3(0, 0, 0.25f), vec3(0.2f, 0.4f, 0.9f), glm::clamp(1.0f + h / 5000.0f, 0.0f, 1.0f))
                            : glm::mix(vec3(0.1f, 0.5f, 0.1f), vec3(1.0f), glm::clamp(h / 5000.0f, 0.0f, 1.0f));
            if (a.z > 0.5f) ce = vec3(0.3f, 0.7f, 1.0f);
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
