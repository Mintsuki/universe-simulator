#include "universe/galaxy.h"
#include "universe/names.h"
#include "core/rng.h"
#include "core/noise.h"

const char* galaxyTypeName(GalaxyType t) {
    switch (t) {
    case GalaxyType::Spiral: return "Spiral galaxy";
    case GalaxyType::Barred: return "Barred spiral galaxy";
    case GalaxyType::Elliptical: return "Elliptical galaxy";
    case GalaxyType::Lenticular: return "Lenticular galaxy";
    case GalaxyType::Irregular: return "Irregular galaxy";
    }
    return "Galaxy";
}

static dquat randomQuat(Rng& r) {
    double u1 = r.uniform(), u2 = r.uniform(), u3 = r.uniform();
    double a = std::sqrt(1 - u1), b = std::sqrt(u1);
    return glm::normalize(dquat(a * std::sin(units::TAU * u2), a * std::cos(units::TAU * u2),
                                b * std::sin(units::TAU * u3), b * std::cos(units::TAU * u3)));
}

double Galaxy::density(const dvec3& pLy, double* young) const {
    dvec3 q = pLy / radius;
    double d = 0.0, y = 0.0;
    switch (type) {
    case GalaxyType::Spiral:
    case GalaxyType::Barred:
    case GalaxyType::Lenticular: {
        double r = std::sqrt(q.x * q.x + q.y * q.y);
        double z = std::abs(q.z);
        double fade = 1.0 - smoothstepd(0.75, 1.15, r);
        // Slight flare of the disk thickness with radius.
        double h = diskHeight * (1.0 + 0.8 * r);
        double disk = std::exp(-r / diskScale) * std::exp(-z / h) * fade;
        double armW = 1.0;
        if (type != GalaxyType::Lenticular) {
            double theta = std::atan2(q.y, q.x);
            double rr = std::max(r, 1e-3);
            double phi = theta - std::log(rr / armStart) / std::tan(pitch);
            phi += twist * cnoise::fbm(q * 3.0, 2, noiseSeed);
            double a = 0.5 + 0.5 * std::cos(arms * phi);
            double arm = std::pow(a, armSharp);
            double armFade = smoothstepd(armStart * 0.6, armStart * 1.3, r);
            armW = lerpd(1.0, (1.0 - armStrength) + armStrength * arm * 2.5, armFade);
            double clump = 0.5 + 0.5 * cnoise::noise(q * 40.0, noiseSeed + 7);
            y = arm * arm * armFade * std::exp(-r / (diskScale * 1.4)) * std::exp(-z / (h * 0.5)) * fade * (0.3 + clump);
        }
        d = disk * armW;
        double rs = glm::length(q / (dvec3(axes) * bulgeRadius));
        d += bulgeAmp * std::exp(-(2.0 * sersicN - 0.33) * std::pow(rs, 1.0 / sersicN));
        if (barLength > 0.0) {
            double rb = std::sqrt(std::pow(q.x / barLength, 2) + std::pow(q.y / (barLength * 0.28), 2) +
                                  std::pow(q.z / (diskHeight * 4.0), 2));
            d += 1.2 * std::exp(-rb * rb * 2.5);
        }
        break;
    }
    case GalaxyType::Elliptical: {
        double rs = glm::length(q / dvec3(axes));
        double fade = 1.0 - smoothstepd(0.6, 1.1, rs);
        d = 30.0 * std::exp(-7.0 * std::pow(std::max(rs, 0.002) / 0.25, 1.0 / sersicN)) * fade + 0.02 * fade * std::exp(-rs * 4);
        break;
    }
    case GalaxyType::Irregular: {
        double n = 0.6 + 0.4 * cnoise::fbm(q * 3.0, 3, noiseSeed);
        for (int i = 0; i < clumpCount; i++) {
            dvec3 c(clumps[i].x, clumps[i].y, clumps[i].z);
            double s = clumps[i].w;
            dvec3 dq = (q - c) / dvec3(1.0, 1.0, 0.6);
            double g = std::exp(-glm::length2(dq) / (s * s));
            d += g * n;
            y += g * n * 0.6;
        }
        double rs = glm::length(q);
        d *= 1.0 - smoothstepd(0.8, 1.2, rs);
        y *= 1.0 - smoothstepd(0.8, 1.2, rs);
        break;
    }
    }
    if (young) *young = y;
    return d;
}

Galaxy generateGalaxy(uint64_t seed, const dvec3& centerLy, bool forceBigSpiral) {
    Galaxy g;
    Rng r(seed);
    g.id = seed;
    g.pos = BigPos(centerLy * units::LY);
    g.orient = randomQuat(r);
    g.noiseSeed = (uint32_t)r.next();

    double t = r.uniform();
    bool dwarf = !forceBigSpiral && r.chance(0.55);
    if (forceBigSpiral) g.type = r.chance(0.5) ? GalaxyType::Barred : GalaxyType::Spiral;
    else if (dwarf) g.type = t < 0.55 ? GalaxyType::Irregular : (t < 0.9 ? GalaxyType::Elliptical : GalaxyType::Spiral);
    else if (t < 0.42) g.type = GalaxyType::Spiral;
    else if (t < 0.66) g.type = GalaxyType::Barred;
    else if (t < 0.84) g.type = GalaxyType::Elliptical;
    else if (t < 0.92) g.type = GalaxyType::Lenticular;
    else g.type = GalaxyType::Irregular;

    if (forceBigSpiral) g.radius = r.range(45000, 65000);
    else if (dwarf) g.radius = r.logUniform(2500, 12000);
    else g.radius = r.logUniform(18000, 110000);

    g.arms = r.chance(0.6) ? 2 : (r.chance(0.5) ? 3 : 4);
    g.pitch = r.range(10.0, 26.0) * units::PI / 180.0;
    g.armSharp = r.range(2.0, 5.0);
    g.armStrength = r.range(0.55, 0.85);
    g.diskScale = r.range(0.22, 0.32);
    g.diskHeight = r.range(0.010, 0.020);
    g.bulgeRadius = r.range(0.08, 0.16);
    g.bulgeAmp = r.range(6.0, 16.0);
    g.sersicN = r.range(1.5, 3.0);
    g.twist = r.range(0.2, 0.7);
    g.dust = r.range(0.6, 1.4);
    g.axes = vec3(1.0f, (float)r.range(0.85, 1.0), (float)r.range(0.6, 0.9));
    g.armStart = r.range(0.08, 0.15);
    if (g.type == GalaxyType::Barred) {
        g.barLength = r.range(0.12, 0.25);
        g.armStart = g.barLength;
    }
    if (g.type == GalaxyType::Lenticular) {
        g.bulgeAmp *= 2.0;
        g.dust *= 0.3;
    }
    if (g.type == GalaxyType::Elliptical) {
        double e = r.range(0.0, 0.7);
        g.axes = vec3(1.0f, (float)(1.0 - e * r.range(0.0, 1.0)), (float)(1.0 - e));
        g.sersicN = r.range(2.5, 4.0);
        g.dust = 0.0;
    }
    if (g.type == GalaxyType::Irregular) {
        g.clumpCount = 3 + (int)(r.uniform() * 6);
        for (int i = 0; i < g.clumpCount; i++) {
            double rr = std::sqrt(r.uniform()) * 0.55;
            double a = r.uniform() * units::TAU;
            g.clumps[i] = vec4((float)(rr * std::cos(a)), (float)(rr * std::sin(a)), (float)(r.normal() * 0.08),
                               (float)r.range(0.12, 0.35));
        }
        g.dust = r.range(0.2, 0.8);
    }

    // Population colours with some per-galaxy variation.
    double warm = r.range(-0.08, 0.08);
    g.colorBulge = vec3(1.0f, (float)(0.80 + warm), (float)(0.58 + warm * 1.5));
    g.colorDisk = vec3(0.98f, (float)(0.93 + warm * 0.5), (float)(0.86 + warm));
    g.colorYoung = vec3((float)r.range(0.5, 0.62), (float)r.range(0.68, 0.78), 1.0f);
    if (g.type == GalaxyType::Elliptical) g.colorDisk = g.colorBulge;

    g.starNorm = 0.025 * r.range(0.7, 1.3);
    if (g.type == GalaxyType::Elliptical) g.starNorm *= 4.0;
    if (g.type == GalaxyType::Irregular) g.starNorm *= 0.25;
    // Rough luminosity, solar units: scales with area.
    g.luminosity = 2.5e10 * std::pow(g.radius / 50000.0, 2.0);

    g.name = makeName(seed ^ 0x5151, 2, 3);
    return g;
}
