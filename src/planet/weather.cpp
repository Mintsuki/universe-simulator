#include "planet/weather.h"
#include "planet/macro.h"
#include "system/system.h"
#include "core/rng.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace weather {

static double h01(uint32_t seed, double epoch, int i, int k) {
    uint64_t e = (uint64_t)(int64_t)std::llround(epoch * 2.0);
    uint64_t h = hashCombine(seed, e, (uint64_t)i, (uint64_t)k + 0x5eedull);
    return (double)(h >> 11) * (1.0 / 9007199254740992.0);
}

vec4 Season::at(double lat) const {
    double x = std::clamp((lat / units::PI + 0.5) * (SEASON_N - 1), 0.0, SEASON_N - 1.001);
    int i = (int)x;
    return glm::mix(t[i], t[i + 1], (float)(x - i));
}

// Sunlight over a day at a latitude with the sun over another: 1 would be the
// sun overhead all day and night.
static double dailySun(double lat, double decl) {
    double c = -std::tan(std::clamp(lat, -1.55, 1.55)) * std::tan(decl);
    double H = std::acos(std::clamp(c, -1.0, 1.0));
    return std::max((H * std::sin(lat) * std::sin(decl) + std::cos(lat) * std::cos(decl) * std::sin(H)) / units::PI, 0.0);
}

Season season(const StarSystem& sys, int index) {
    Season out;
    const Body& b = sys.bodies[index];
    // The year is that of the planet a moon belongs to.
    int p = index;
    while (sys.bodies[p].parent >= 0 && sys.bodies[sys.bodies[p].parent].type != BodyType::Star) p = sys.bodies[p].parent;
    const Body& P = sys.bodies[p];
    const Body* star = nullptr;
    double best = 0;
    for (auto& s : sys.bodies)
        if (s.alive && s.type == BodyType::Star) {
            double e = s.luminosity / std::max(glm::length2(s.pos - P.pos), 1.0);
            if (e > best) best = e, star = &s;
        }
    if (!star || p < 0 || P.type == BodyType::Star) return out;
    dvec3 r = P.pos - star->pos, v = P.vel - star->vel;
    double mu = units::G * (star->mass + P.mass), rl = glm::length(r);
    double inv = 2.0 / rl - glm::dot(v, v) / mu;
    dvec3 h = glm::cross(r, v);
    if (inv <= 0.0 || glm::length2(h) <= 0.0) return out; // not bound to it
    double a = 1.0 / inv, n = std::sqrt(mu / (a * a * a));
    dvec3 normal = glm::normalize(h), ev = glm::cross(v, h) / mu - r / rl;
    double ecc = std::min(glm::length(ev), 0.9);
    dvec3 peri = ecc > 1e-6 ? ev / ecc : r / rl, side = glm::cross(normal, peri);
    double nu = std::atan2(glm::dot(r, side), glm::dot(r, peri));
    double E0 = 2.0 * std::atan(std::sqrt((1.0 - ecc) / (1.0 + ecc)) * std::tan(nu * 0.5)), M0 = E0 - ecc * std::sin(E0);
    dvec3 axis = b.axisFrame * dvec3(0, 0, 1);
    out.year = 2.0 * units::PI / n;
    out.tilt = std::acos(std::clamp(glm::dot(axis, normal), -1.0, 1.0));
    dvec3 lean = axis - normal * glm::dot(axis, normal), sunNow = -r / rl;
    if (glm::length2(lean) > 1e-12)
        out.phase = std::fmod(std::atan2(glm::dot(normal, glm::cross(lean, sunNow)), glm::dot(lean, sunNow)) / (2.0 * units::PI) + 1.25, 1.0);
    // The past year of sunshine, then how land, lakes and sea remember it: each
    // like a slab warmed by the sun and cooling to space, at its own pace.
    constexpr int K = 48;
    double decl[K], power[K];
    for (int k = 0; k < K; k++) {
        double M = M0 - 2.0 * units::PI * k / K, E = M;
        for (int it = 0; it < 8; it++) E -= (E - ecc * std::sin(E) - M) / (1.0 - ecc * std::cos(E));
        dvec3 q = peri * (std::cos(E) - ecc) + side * (std::sqrt(1.0 - ecc * ecc) * std::sin(E));
        double d = glm::length(q);
        decl[k] = std::asin(std::clamp(glm::dot(axis, -q / d), -1.0, 1.0));
        power[k] = 1.0 / (d * d);
    }
    out.declination = decl[0];
    bool thin = b.atm.pressure < 0.3;
    const double day = 86400.0, tau[3] = {(thin ? 8.0 : 25.0) * day, 200.0 * day, 70.0 * day};
    double gain = 130.0 * std::clamp(b.temperature / 288.0, 0.2, 2.0) / std::sqrt(std::clamp((double)b.atm.pressure, 0.6, 50.0));
    double w[3][K], wt[3][K];
    for (int m = 0; m < 3; m++) {
        double sum = 0;
        for (int k = 0; k < K; k++) sum += w[m][k] = std::exp(-out.year * k / K / tau[m]);
        for (int k = 0; k < K; k++) w[m][k] /= sum;
        for (int k = 0; k < K; k++) wt[m][k] = w[m][(k + K - 2) % K]; // two steps back
    }
    for (int k = 0; k < K; k++) out.airDecl += w[0][k] * decl[k];
    for (int j = 0; j < SEASON_N; j++) {
        double lat = ((double)j / (SEASON_N - 1) - 0.5) * units::PI, q[K], mean = 0;
        for (int k = 0; k < K; k++) mean += q[k] = dailySun(lat, decl[k]) * power[k];
        mean /= K;
        double x[3] = {0, 0, 0}, before = 0;
        for (int m = 0; m < 3; m++)
            for (int k = 0; k < K; k++) x[m] += w[m][k] * (q[k] - mean);
        for (int k = 0; k < K; k++) before += wt[0][k] * (q[k] - mean);
        // (Winds even out the extremes of the poles.)
        double g = gain * (1.0 - 0.35 * smoothstepd(1.0, 1.5, std::abs(lat)));
        out.t[j] = vec4((float)(g * x[0]), (float)(g * x[1]), (float)(g * x[2]), (float)std::clamp(g * (x[0] - before) / 2.5, -1.0, 1.0));
    }
    return out;
}

// What lies under the weather, per body, and how the storms fared over it.
struct Surface {
    std::shared_ptr<const PlanetMacro> macro;
    Season season;
    struct Fed { double epoch = -1e30, t = -1e30; float s[CYCLONES]; };
    Fed fed[4];
    int next = 0;
};
static std::unordered_map<uint64_t, Surface> surfaces;

void setSurface(uint64_t body, std::shared_ptr<const PlanetMacro> macro, const Season& season) {
    Surface& s = surfaces[body];
    if (s.macro != macro)
        for (auto& f : s.fed) f = Surface::Fed();
    s.macro = std::move(macro);
    s.season = season;
}

static dvec3 rotZ(const dvec3& p, double a) {
    double c = std::cos(a), s = std::sin(a);
    return dvec3(c * p.x - s * p.y, s * p.x + c * p.y, p.z);
}

// Strength of the storms of an epoch at time t: they drift with the wind, and
// take from or lose to whatever they cross.
static void feed(const Body& b, double epoch, double t, const Cyclone cs[CYCLONES], float out[CYCLONES]) {
    auto it = surfaces.find(b.id);
    if (it == surfaces.end() || !it->second.macro) {
        std::fill(out, out + CYCLONES, 0.8f);
        return;
    }
    Surface& S = it->second;
    double bucket = std::floor(t / 900.0);
    for (auto& f : S.fed)
        if (f.epoch == epoch && f.t == bucket) {
            std::copy(f.s, f.s + CYCLONES, out);
            return;
        }
    const PlanetMacro& m = *S.macro;
    bool seas = b.surf.liquid == 1 && b.surf.waterFraction > 0.0f;
    // (Half epochs begin half a period before their number, see epochs().)
    double f1 = std::clamp(t / PERIOD - (epoch - std::floor(epoch) > 0.25 ? epoch - 1.0 : epoch), 0.0, 1.0);
    for (int i = 0; i < CYCLONES; i++) {
        bool tropical = i >= 5;
        dvec3 c0(cs[i].center);
        double lat = std::asin(std::clamp(c0.z, -1.0, 1.0)), om = zonalOmega(b, lat);
        double winter = std::clamp(-S.season.airDecl * (lat > 0 ? 1.0 : -1.0) / 0.4, -1.0, 1.0);
        vec4 warm = S.season.at(lat);
        double I = tropical ? 0.15 : 0.6;
        const double STEP = 1.0 / 24.0; // three hours
        for (double f = 0.0; f < f1; f += STEP) {
            dvec3 c = rotZ(c0, om * f * PERIOD);
            dvec3 e = glm::normalize(glm::cross(dvec3(0, 0, 1), c)), n = glm::cross(c, e);
            double water = 0, tw = 0;
            for (int k = 0; k < 5; k++) {
                double a = cs[i].radius * 0.6;
                dvec3 d = k == 0 ? c : glm::normalize(c + (k == 1 ? e : k == 2 ? -e : k == 3 ? n : -n) * a);
                vec2 sea = m.sea(d);
                water += sea.x * 0.2;
                tw += sea.x * 0.2 * (sea.y + warm.y);
            }
            tw = water > 0.02 ? tw / water : 0.0;
            double target, hours;
            if (tropical) {
                target = seas ? 1.2 * smoothstepd(25.0, 29.0, tw) * smoothstepd(0.35, 0.8, water) : 0.0;
                hours = target > I ? 16.0 : 9.0 + 12.0 * water;
            } else {
                target = (seas ? 0.55 + 0.45 * water : 0.8) * (1.0 + 0.3 * winter);
                hours = 24.0;
            }
            double dt = std::min(STEP, f1 - f) * PERIOD / 3600.0;
            I += (target - I) * (1.0 - std::exp(-dt / hours));
        }
        out[i] = (float)I;
    }
    Surface::Fed& f = S.fed[S.next++ & 3];
    f.epoch = epoch;
    f.t = bucket;
    std::copy(out, out + CYCLONES, f.s);
}

void cyclones(const Body& b, double epoch, double t, Cyclone out[CYCLONES]) {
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
    float fed[CYCLONES];
    feed(b, epoch, t, out, fed);
    for (int i = 0; i < CYCLONES; i++) {
        out[i].strength = fed[i];
        out[i].vmax *= fed[i];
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

void dustStorms(const Body& b, double t, DustStorm out[DUST_STORMS]) {
    const double DAY = 86400.0;
    // One that may swallow the planet, and two lesser ones out of step with each other.
    const double slot[DUST_STORMS] = {70.0 * DAY, 16.0 * DAY, 16.0 * DAY}, odds[DUST_STORMS] = {0.4, 0.85, 0.7};
    for (int k = 0; k < DUST_STORMS; k++) {
        DustStorm& d = out[k];
        d = DustStorm();
        const double x = t / slot[k] + 0.5 * k;
        const int64_t n = (int64_t)std::floor(x);
        auto h = [&](int q) { return chance01(b.surf.seed ^ 0xD057u, k, 0, n, q); };
        if (h(0) > odds[k]) continue;
        const double age = ((x - (double)n) * slot[k] - h(1) * 0.15 * slot[k]) / DAY; // days since it began
        if (age <= 0.0) continue;
        const double lat = (h(2) < 0.5 ? -1.0 : 1.0) * (0.15 + 0.6 * h(3)), lon = 2.0 * units::PI * h(4) + zonalOmega(b, lat) * age * DAY * 0.5;
        d.center = vec3((float)(std::cos(lat) * std::cos(lon)), (float)(std::cos(lat) * std::sin(lon)), (float)std::sin(lat));
        if (k == 0) {
            d.radius = (float)(0.08 + 3.3 * ramp(0.5, 11.0, age));
            d.amount = (float)((0.75 + 0.25 * h(5)) * ramp(0.0, 1.5, age) * (age < 18.0 ? 1.0 : std::exp(-(age - 18.0) / 9.0)) * ramp(59.0, 50.0, age));
        } else {
            const double most = 0.18 + 0.4 * h(6), last = 5.0 + 6.0 * h(7);
            d.radius = (float)(0.04 + most * ramp(0.0, 0.6 * last, age));
            d.amount = (float)((0.55 + 0.45 * h(5)) * ramp(0.0, 0.8, age) * ramp(last * 1.25, 0.7 * last, age));
        }
    }
}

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
    warm *= ramp(0.35, 0.65, s.humidity); // (storms feed on moist air)
    double shear = 0.12 + 0.88 * ramp(12.0, 28.0, lat) * (1.0 - ramp(52.0, 66.0, lat));
    if (s.water) {
        // Waterspouts: warm sea under growing cumulus, seldom strong.
        o.kind = Vortex::Waterspout;
        o.chance = (0.004 * ramp(0.62, 0.85, s.type) * ramp(0.4, 0.7, s.cover) + 0.01 * cb * shear) * ramp(17.0, 25.0, s.waterC);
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
        cyclones(b, set == 0 ? ea : eb, t, cs);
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
