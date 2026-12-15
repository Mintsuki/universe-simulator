// CPU-side gradient noise in double precision, used by generators that do not
// need to match a GPU shader bit-for-bit (galaxy shapes, universe structure).
#pragma once

#include "core/math.h"
#include <cstdint>

namespace cnoise {

inline uint32_t hash3(int32_t x, int32_t y, int32_t z, uint32_t seed) {
    uint32_t h = seed * 0x9E3779B1u;
    h ^= (uint32_t)x * 0x85EBCA77u;
    h = (h << 13) | (h >> 19);
    h ^= (uint32_t)y * 0xC2B2AE3Du;
    h = (h << 13) | (h >> 19);
    h ^= (uint32_t)z * 0x27D4EB2Fu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

inline dvec3 grad(uint32_t h) {
    // 12 edge directions of a cube plus jitter-free selection.
    static const dvec3 g[16] = {
        {1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0}, {1, 0, 1}, {-1, 0, 1}, {1, 0, -1}, {-1, 0, -1},
        {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1}, {1, 1, 0}, {-1, 1, 0}, {0, -1, 1}, {0, -1, -1}};
    return g[h & 15];
}

// Gradient noise, roughly in [-1,1].
inline double noise(const dvec3& p, uint32_t seed = 0) {
    dvec3 fl = glm::floor(p);
    int32_t ix = (int32_t)fl.x, iy = (int32_t)fl.y, iz = (int32_t)fl.z;
    dvec3 f = p - fl;
    dvec3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    double n[8];
    for (int i = 0; i < 8; i++) {
        int dx = i & 1, dy = (i >> 1) & 1, dz = (i >> 2) & 1;
        n[i] = glm::dot(grad(hash3(ix + dx, iy + dy, iz + dz, seed)), f - dvec3(dx, dy, dz));
    }
    double x00 = lerpd(n[0], n[1], u.x), x10 = lerpd(n[2], n[3], u.x);
    double x01 = lerpd(n[4], n[5], u.x), x11 = lerpd(n[6], n[7], u.x);
    return lerpd(lerpd(x00, x10, u.y), lerpd(x01, x11, u.y), u.z) * 1.1;
}

inline double fbm(dvec3 p, int octaves, uint32_t seed = 0, double lac = 2.0, double gain = 0.5) {
    double s = 0, a = 1, norm = 0;
    for (int i = 0; i < octaves; i++) {
        s += a * noise(p, seed + (uint32_t)i * 101u);
        norm += a;
        a *= gain;
        p *= lac;
    }
    return s / norm;
}

inline double ridged(dvec3 p, int octaves, uint32_t seed = 0) {
    double s = 0, a = 1, norm = 0, w = 1;
    for (int i = 0; i < octaves; i++) {
        double n = 1.0 - std::abs(noise(p, seed + (uint32_t)i * 131u));
        n *= n;
        s += a * n * w;
        w = clampd(n * 2.0, 0.0, 1.0);
        norm += a;
        a *= 0.5;
        p *= 2.0;
    }
    return s / norm;
}

} // namespace cnoise
