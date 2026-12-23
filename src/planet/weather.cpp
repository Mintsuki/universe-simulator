#include "planet/weather.h"
#include "system/body.h"
#include "core/rng.h"
#include <algorithm>
#include <cmath>

namespace weather {

static double h01(uint32_t seed, double epoch, int i, int k) {
    uint64_t e = (uint64_t)(int64_t)std::llround(epoch * 2.0);
    uint64_t h = hashCombine(seed, e, (uint64_t)i, (uint64_t)k + 0x5eedull);
    return (double)(h >> 11) * (1.0 / 9007199254740992.0);
}

void cyclones(const Body& b, double epoch, Cyclone out[CYCLONES]) {
    float storm = b.atm.stormFrequency;
    for (int i = 0; i < CYCLONES; i++) {
        bool tropical = i >= 5;
        double slat = tropical ? h01(b.surf.seed, epoch, i, 0) * 0.25 + 0.12 : h01(b.surf.seed, epoch, i, 0) * 0.5 + 0.55;
        if (h01(b.surf.seed, epoch, i, 1) > 0.5) slat = -slat;
        double slon = h01(b.surf.seed, epoch, i, 2) * 2.0 * units::PI;
        double s = h01(b.surf.seed, epoch, i, 3);
        Cyclone& c = out[i];
        c.center = vec3(std::cos(slat) * std::cos(slon), std::cos(slat) * std::sin(slon), std::sin(slat));
        c.radius = tropical ? 0.06f : 0.16f;
        // Northern storms turn counterclockwise seen from above, southern ones clockwise.
        c.twist = (float)(storm * (tropical ? 9.0 : 5.0) * s * (slat > 0 ? 1.0 : -1.0));
        c.vmax = (float)(storm * (tropical ? 55.0 : 28.0) * s);
    }
}

double zonalOmega(const Body& b, double lat) {
    return (0.25 - 0.55 * std::cos(4.0 * lat)) * b.atm.windSpeed * 4e-6;
}

void epochs(double t, double& ea, double& eb, double& wa, double& fa, double& fb) {
    double x = t / PERIOD;
    ea = std::floor(x);
    eb = std::floor(x + 0.5) + 0.5;
    fa = x - ea;
    fb = x + 0.5 - std::floor(x + 0.5);
    wa = 1.0 - std::abs(fa * 2.0 - 1.0);
}

double chance01(uint32_t seed, int64_t x, int64_t y, int64_t slot, int salt) {
    uint64_t h = hashCombine(hashCombine(seed, (uint64_t)x, (uint64_t)y), (uint64_t)slot, (uint64_t)salt + 0x70f0ull);
    return (double)(h >> 11) * (1.0 / 9007199254740992.0);
}

static double ramp(double a, double b, double x) { return smoothstepd(a, b, x); }

VortexOdds vortexOdds(const Body& b, const Site& s) {
    VortexOdds o;
    if (!b.atm.present || !b.atm.clouds || b.atm.opaqueDeck) return o;
    if (b.type == BodyType::Desert || (s.precip < 0.02f && s.cover < 0.35f && !s.water)) {
        // Dust devils: strong sun on dry, open ground under a clear sky.
        double heat = b.type == BodyType::Desert ? ramp(-55.0, -35.0, s.tempC) : ramp(24.0, 34.0, s.tempC); // (not over frost)
        o.kind = Vortex::DustDevil;
        o.chance = 0.75 * ramp(0.35, 0.75, s.sunUp) * heat * (1.0 - ramp(0.4, 0.75, s.rough)) * (1.0 - ramp(0.3, 0.6, b.type == BodyType::Desert ? s.precip : 0.0f));
        o.power = b.type == BodyType::Desert ? 0.5 : 0.2;
        return o;
    }
    if (b.type != BodyType::Terrestrial && b.type != BodyType::Ocean) return o;
    double lat = std::abs(s.latitude) * 180.0 / units::PI;
    double cb = ramp(0.45, 0.9, s.storm) * ramp(0.75, 0.95, s.type);
    double warm = ramp(9.0, 19.0, s.tempC) * (1.0 - ramp(36.0, 44.0, s.tempC));
    // Winds that turn with height, the makings of a rotating storm, belong to the
    // middle latitudes.
    double shear = 0.12 + 0.88 * ramp(12.0, 28.0, lat) * (1.0 - ramp(52.0, 66.0, lat));
    if (s.water) {
        // Waterspouts: warm sea under growing cumulus, seldom strong.
        o.kind = Vortex::Waterspout;
        o.chance = (0.004 * ramp(0.62, 0.85, s.type) * ramp(0.4, 0.7, s.cover) + 0.01 * cb * shear) * ramp(17.0, 25.0, s.tempC);
        o.power = 0.15 + 0.35 * cb * shear;
        return o;
    }
    o.kind = Vortex::Tornado;
    o.chance = 0.09 * cb * warm * shear * (1.0 - 0.85 * ramp(0.35, 0.7, s.rough));
    o.power = cb * warm * shear;
    return o;
}

double hailOdds(const Body& b, const Site& s) {
    if (b.type != BodyType::Terrestrial && b.type != BodyType::Ocean) return 0.0;
    // Strong updraughts; melted on the way down over hot tropical ground, snow
    // over cold ground.
    return ramp(0.4, 0.8, s.storm) * ramp(0.7, 0.9, s.type) * ramp(1.0, 7.0, s.tempC) * (1.0 - 0.8 * ramp(27.0, 33.0, s.tempC));
}

double fallScale(const Body& b) {
    double g = b.gm() / (b.radius * b.radius);
    double mu = b.type == BodyType::Titan ? 0.028 : 0.029;
    double rho = std::max(b.atm.pressure, 0.002) * 1e5 * mu / (8.314 * std::max(b.temperature, 60.0));
    double drop = b.type == BodyType::Titan ? 0.45 * 3.0 : 1.0; // light methane, but big drops
    return std::sqrt(g / 9.81 * 1.225 / rho * drop);
}

static dvec3 rotZ(const dvec3& p, double a) {
    double c = std::cos(a), s = std::sin(a);
    return dvec3(c * p.x - s * p.y, s * p.x + c * p.y, p.z);
}

dvec3 wind(const Body& b, const dvec3& dirB, double t, double heightFrac) {
    if (!b.atm.present) return dvec3(0.0);
    double lat = std::asin(std::clamp(dirB.z, -1.0, 1.0));
    double om = zonalOmega(b, lat);
    dvec3 w = dvec3(-dirB.y, dirB.x, 0.0) * (om * b.radius); // d/dt of rotZ: eastward, cos(lat) built in
    double ea, eb, wa, fa, fb;
    epochs(t, ea, eb, wa, fa, fb);
    for (int set = 0; set < 2; set++) {
        double f = set == 0 ? fa : fb, weight = set == 0 ? wa : 1.0 - wa;
        if (weight <= 0.0) continue;
        Cyclone cs[CYCLONES];
        cyclones(b, set == 0 ? ea : eb, cs);
        // Storms sit still in the epoch's advected frame.
        double back = -om * f * PERIOD;
        dvec3 d = rotZ(dirB, back);
        dvec3 wc(0.0);
        for (const Cyclone& c : cs) {
            dvec3 cc(c.center);
            double dist = std::acos(std::clamp(glm::dot(d, cc), -1.0, 1.0));
            if (dist > c.radius * 5.0 || dist < 1e-9) continue;
            double v = c.vmax * (dist / c.radius) * std::exp(1.0 - dist / c.radius);
            dvec3 tang = glm::normalize(glm::cross(cc, d)) * (c.twist >= 0.0f ? 1.0 : -1.0);
            wc += tang * v;
        }
        w += rotZ(wc, -back) * weight;
    }
    // Friction slows the wind near the ground.
    return w * (0.45 + 0.55 * std::clamp(heightFrac, 0.0, 1.0));
}

} // namespace weather
