// Procedural galaxy description and its stellar density model. The same shape
// parameters drive the CPU star sampler and the GPU volumetric renderer.
#pragma once

#include "core/math.h"
#include <string>
#include <cstdint>

enum class GalaxyType : int { Spiral = 0, Barred = 1, Elliptical = 2, Lenticular = 3, Irregular = 4 };

const char* galaxyTypeName(GalaxyType t);

struct Galaxy {
    uint64_t id = 0;
    GalaxyType type = GalaxyType::Spiral;
    BigPos pos;               // centre
    dquat orient{1, 0, 0, 0}; // galaxy-local -> world
    double radius = 50000.0;  // visible radius in light years
    std::string name;

    // Shape parameters, lengths in units of radius.
    int arms = 2;
    double pitch = 0.3;       // radians
    double armSharp = 3.0;
    double armStrength = 0.7;
    double armStart = 0.12;
    double diskScale = 0.28;  // exponential scale length
    double diskHeight = 0.015;
    double bulgeRadius = 0.08;
    double bulgeAmp = 4.0;
    double barLength = 0.0;
    vec3 axes{1, 1, 1};       // ellipsoid axes for ellipticals/bulges
    double sersicN = 3.0;
    double dust = 1.0;
    double twist = 0.0;       // random swirl warp strength
    uint32_t noiseSeed = 0;

    // Irregular clumps (galaxy-local, units of radius).
    int clumpCount = 0;
    vec4 clumps[8];

    vec3 colorBulge{1.0f, 0.82f, 0.6f};
    vec3 colorDisk{0.95f, 0.92f, 0.9f};
    vec3 colorYoung{0.55f, 0.7f, 1.0f};

    double starNorm = 0.025;  // stars / ly^3 at density 1
    double luminosity = 1e10; // total, solar units (for far rendering)

    // Normalised density at a galaxy-local point given in light years.
    // young (optional) receives the young-population weight (spiral arms, HII).
    double density(const dvec3& pLy, double* young = nullptr) const;
    // Stars per cubic light year.
    double starDensity(const dvec3& pLy, double* young = nullptr) const { return starNorm * density(pLy, young); }

    dvec3 toLocalLy(const BigPos& p) const {
        dvec3 d = p - pos;
        return glm::inverse(orient) * d / units::LY;
    }
    BigPos fromLocalLy(const dvec3& l) const { return pos + (orient * (l * units::LY)); }
};

Galaxy generateGalaxy(uint64_t seed, const dvec3& centerLy, bool forceBigSpiral);
