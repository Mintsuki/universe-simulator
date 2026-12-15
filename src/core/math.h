// Core math: constants, vector aliases and the BigPos coordinate type that
// spans the whole universe with sub-millimetre precision near the camera.
#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/norm.hpp>
#include <cmath>
#include <cstdint>

using glm::vec2;
using glm::vec3;
using glm::vec4;
using glm::ivec2;
using glm::ivec3;
using glm::ivec4;
using glm::uvec3;
using glm::mat3;
using glm::mat4;
using glm::dvec2;
using glm::dvec3;
using glm::dvec4;
using glm::dmat3;
using glm::dmat4;
using glm::dquat;
using glm::quat;

namespace units {
constexpr double PI = 3.14159265358979323846;
constexpr double TAU = 2.0 * PI;
constexpr double G = 6.67430e-11;
constexpr double C = 299792458.0;
constexpr double LY = 9.4607304725808e15;
constexpr double PC = 3.0856775814913673e16;
constexpr double AU = 1.495978707e11;
constexpr double KM = 1000.0;
constexpr double M_SUN = 1.98847e30;
constexpr double R_SUN = 6.957e8;
constexpr double L_SUN = 3.828e26;
constexpr double T_SUN = 5772.0;
constexpr double M_EARTH = 5.9722e24;
constexpr double R_EARTH = 6.371e6;
constexpr double M_JUPITER = 1.89813e27;
constexpr double R_JUPITER = 6.9911e7;
constexpr double DAY = 86400.0;
constexpr double YEAR = 365.25 * DAY;
constexpr double SIGMA_SB = 5.670374419e-8;
} // namespace units

// Universe-scale position: integer cells of 2^42 m (~29 AU) plus a double
// offset inside the cell. Differences between nearby BigPos values are exact
// to well under a millimetre; far differences degrade gracefully to double.
struct BigPos {
    static constexpr double CELL = 4398046511104.0; // 2^42 m
    int64_t c[3] = {0, 0, 0};
    dvec3 o{0.0};

    BigPos() = default;
    explicit BigPos(const dvec3& meters) { o = meters; normalize(); }

    void normalize() {
        for (int i = 0; i < 3; i++) {
            if (o[i] >= CELL || o[i] < 0.0) {
                double f = std::floor(o[i] / CELL);
                c[i] += (int64_t)f;
                o[i] -= f * CELL;
                if (o[i] >= CELL) { o[i] -= CELL; c[i] += 1; }
                if (o[i] < 0.0) { o[i] += CELL; c[i] -= 1; }
            }
        }
    }
    BigPos operator+(const dvec3& d) const {
        BigPos r = *this;
        // Split a huge offset into whole cells first so the double add stays precise.
        for (int i = 0; i < 3; i++) {
            double f = std::floor(d[i] / CELL);
            r.c[i] += (int64_t)f;
            r.o[i] += d[i] - f * CELL;
        }
        r.normalize();
        return r;
    }
    BigPos& operator+=(const dvec3& d) { *this = *this + d; return *this; }
    BigPos operator-(const dvec3& d) const { return *this + (-d); }
    // Vector from b to this, in metres.
    dvec3 operator-(const BigPos& b) const {
        return dvec3((double)(c[0] - b.c[0]) * CELL + (o[0] - b.o[0]),
                     (double)(c[1] - b.c[1]) * CELL + (o[1] - b.o[1]),
                     (double)(c[2] - b.c[2]) * CELL + (o[2] - b.o[2]));
    }
    // Approximate absolute position in metres (only meaningful for coarse use).
    dvec3 approx() const {
        return dvec3((double)c[0] * CELL + o[0], (double)c[1] * CELL + o[1], (double)c[2] * CELL + o[2]);
    }
};

inline float saturate(float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); }
inline double clampd(double x, double a, double b) { return x < a ? a : (x > b ? b : x); }
inline double lerpd(double a, double b, double t) { return a + (b - a) * t; }
inline double smoothstepd(double a, double b, double x) {
    double t = clampd((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// Rotation that maps +Z to the given unit vector (any twist).
inline dmat3 basisFromZ(const dvec3& z) {
    dvec3 up = std::abs(z.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0);
    dvec3 x = glm::normalize(glm::cross(up, z));
    dvec3 y = glm::cross(z, x);
    return dmat3(x, y, z);
}

// Equal-angle cube sphere mapping shared by the macro maps and the terrain quadtree.
// Faces: 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z. Face coordinates a,b in [-1,1].
struct CubeFace {
    dvec3 n, t, b;
};
inline const CubeFace& cubeFace(int f) {
    static const CubeFace faces[6] = {
        {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
        {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
        {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},
        {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
        {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},
        {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
    };
    return faces[f];
}
inline dvec3 cubeToSphere(int face, double a, double b) {
    const CubeFace& F = cubeFace(face);
    double ta = std::tan(a * units::PI * 0.25), tb = std::tan(b * units::PI * 0.25);
    return glm::normalize(F.n + ta * F.t + tb * F.b);
}
inline void sphereToCube(const dvec3& d, int& face, double& a, double& b) {
    dvec3 ad = glm::abs(d);
    if (ad.x >= ad.y && ad.x >= ad.z) face = d.x > 0 ? 0 : 1;
    else if (ad.y >= ad.z) face = d.y > 0 ? 2 : 3;
    else face = d.z > 0 ? 4 : 5;
    const CubeFace& F = cubeFace(face);
    double dn = glm::dot(d, F.n);
    a = std::atan(glm::dot(d, F.t) / dn) * 4.0 / units::PI;
    b = std::atan(glm::dot(d, F.b) / dn) * 4.0 / units::PI;
}

inline vec3 toF(const dvec3& v) { return vec3((float)v.x, (float)v.y, (float)v.z); }
inline mat3 toF(const dmat3& m) { return mat3(m); }
