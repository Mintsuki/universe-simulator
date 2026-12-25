#include "system/giant_weather.h"
#include "system/body.h"
#include "core/rng.h"
#include <algorithm>
#include <cmath>
#include <glm/gtx/norm.hpp>

using namespace units;

namespace giants {

static constexpr double DAY = 86400.0, YEAR = 365.25 * DAY, TAU = 2.0 * PI;

static double ramp(double a, double c, double x) { return smoothstepd(a, c, x); }

// (The same in shaders/giant/clouds.glsl, bandX().)
double bandAt(const Body& b, double lat) {
    const double seed = (double)(b.surf.seed % 1000) * 0.0137, F = b.surf.bandCount * 2.0 / PI;
    return BANDS / 2 + F * (lat + 0.075 * std::sin(5.3 * lat + seed) + 0.048 * std::sin(11.7 * lat + 2.0 * seed)) + 0.5 + 0.2 * std::sin(seed * 9.1);
}

Band band(const Body& b, int k, double t) {
    Rng r(hashCombine(b.surf.seed, 0xBA2Dull, (uint64_t)k));
    const int middle = (int)std::floor(bandAt(b, 0.0));
    const bool belt = ((k - middle) & 1) != 0; // (a bright zone lies along the equator)
    Band B;
    B.spin = 4e-6 * (belt ? -1.0 : 1.0) * r.range(0.2, 1.0);
    if (k == middle) B.spin = 4.6e-6;
    const double pick = r.uniform(), more = r.uniform(), stir = r.uniform(), tall = r.uniform();
    B.hue = (float)(belt ? (pick < 0.45 ? 0.25 : pick < 0.8 ? 0.5 : 0.72) + 0.08 * (more - 0.5) : (pick < 0.7 ? 0.0 : pick < 0.85 ? 0.93 : 0.1) + 0.05 * more);
    B.bright = (float)(belt ? 0.56 + 0.3 * more : 0.84 + 0.24 * more);
    B.restless = (float)(belt ? 0.75 + 0.65 * stir : 0.3 + 0.5 * stir);
    B.high = (float)(belt ? -0.35 + 0.45 * tall : 0.1 + 0.45 * tall);
    // (Not a zebra: now and then two neighbours are nearly alike.)
    if (k != middle && r.chance(0.3)) {
        B.bright = (float)(0.72 + 0.2 * more);
        B.high = (float)(-0.05 + 0.3 * tall);
        B.hue = (float)(belt ? 0.12 + 0.1 * pick : 0.2 * pick);
    }
    if (b.type == BodyType::IceGiant) { // hazier, one band much like the other
        B.bright = 0.88f + 0.35f * (B.bright - 0.85f);
        B.high = 0.12f + 0.5f * B.high;
    }
    // Now and then a belt fades under white cloud for a year or two, and comes back.
    const double years = r.range(6.0, 17.0), f = ramp(0.8, 0.97, 0.5 + 0.5 * std::sin(TAU * (t / (years * YEAR) + r.uniform())));
    if (belt) {
        B.bright += (float)(f * (1.02 - B.bright));
        B.high += (float)(f * (0.35 - B.high));
        B.restless *= (float)(1.0 - 0.5 * f);
    }
    return B;
}

double jet(const Body& b, double lat) {
    const double u = bandAt(b, lat) - 0.5, k = std::floor(u);
    const auto spin = [&](double i) { return band(b, std::clamp((int)i, 0, BANDS - 1), 0.0).spin; };
    const double w = ramp(0.3, 0.7, u - k);
    return w <= 0.0 ? spin(k) : w >= 1.0 ? spin(k + 1.0) : spin(k) * (1.0 - w) + spin(k + 1.0) * w;
}
static double turned(double x) { return std::fmod(x, TAU); }

// The n-th of a row of things that come one after the other, each in a span of time of its own.
struct Turn {
    double age;  // since its span began (s)
    double span; // its length (s)
    Rng dice;
    Turn(const Body& b, int what, int k, double t, double length) : dice(0) {
        Rng own(hashCombine(b.surf.seed, 0x6A5Eull + (uint64_t)what, (uint64_t)k));
        span = length * own.range(0.75, 1.3);
        const double x = t / span + own.uniform() * 50.0, n = std::floor(x);
        age = (x - n) * span;
        dice = Rng(hashCombine(b.surf.seed, 0x6A5Full + (uint64_t)what, hashCombine(1, (uint64_t)k, (uint64_t)(int64_t)n)));
    }
};

Weather weather(const Body& b, double t) {
    Weather w;
    const bool ice = b.type == BodyType::IceGiant;
    int n = 0;
    const int great = std::min(b.surf.storms, 4);
    for (int k = 0; k < great; k++) {
        Vortex& v = w.vortex[n++];
        if (!ice) {
            // Great ovals live for centuries. They shrink and grow again over decades, their colour deepens and
            // pales within years, and they rock to and fro in their jet every three months.
            Rng r(hashCombine(b.surf.seed, 0x570ull, (uint64_t)k));
            v.lat = r.range(-0.6, 0.6);
            const double lon0 = r.range(0.0, TAU), size = 0.06 + 0.035 * k + 0.03 * r.uniform(), p1 = r.uniform() * TAU, p2 = r.uniform() * TAU;
            const double rock = std::sin(TAU * t / (90.0 * DAY) + p1);
            v.lon = lon0 + turned(t * jet(b, v.lat)) + 0.018 * rock;
            v.radius = (float)(size * (0.86 + 0.14 * std::sin(TAU * t / (37.0 * YEAR) + p2) + 0.02 * rock));
            v.squash = (float)(1.65 + 0.25 * std::sin(TAU * t / (37.0 * YEAR) + p2)); // (rounder as it shrinks)
            v.red = (float)(0.62 + 0.38 * std::sin(TAU * t / (6.3 * YEAR) + p1 * 2.0));
            v.strength = 1.0f;
        } else {
            // Dark spots of ice giants form in the middle latitudes, are drawn towards the equator, and fall
            // apart within some years.
            Turn u(b, 1, k, t, 5.0 * YEAR);
            const double f = u.age / u.span, side = u.dice.chance(0.5) ? 1.0 : -1.0;
            v.lat = side * (u.dice.range(0.55, 0.75) - 0.45 * ramp(0.15, 0.95, f));
            v.lon = u.dice.uniform() * TAU + turned(t * jet(b, side * 0.45)) + 6.0 * f;
            v.radius = (float)(u.dice.range(0.08, 0.13) * ramp(0.0, 0.12, f) * (1.0 - 0.4 * f));
            v.squash = (float)(1.9 + 0.5 * std::sin(TAU * u.age / (8.0 * DAY))); // (they wobble like jelly, in a week)
            v.red = 1.0f;
            v.strength = (float)(ramp(0.0, 0.08, f) * ramp(0.95, 0.7, f));
        }
        v.spin = (float)turned(t * 1.2e-5 * (v.lat > 0 ? -1.0 : 1.0)); // (anticyclones)
    }
    // Lesser ovals, some months to a year or two each: white when young, a few redden.
    if (!ice)
        for (int k = 0; n < VORTICES && k < 10; k++) {
            Turn u(b, 2, k, t, 420.0 * DAY);
            Vortex v;
            const double f = u.age / u.span, lasts = u.dice.range(0.35, 0.95);
            if (f > lasts) continue;
            v.lat = (k & 1 ? 1.0 : -1.0) * u.dice.range(0.2, 0.95);
            const double drift = jet(b, v.lat);
            v.lon = u.dice.uniform() * TAU + turned(t * drift);
            v.radius = (float)(u.dice.range(0.012, 0.034) * (0.6 + 0.4 * ramp(0.0, 0.3 * lasts, f)));
            v.red = (float)(u.dice.chance(0.25) ? 0.7 * ramp(0.4 * lasts, 0.8 * lasts, f) : 0.0);
            v.squash = (float)u.dice.range(1.3, 1.8);
            v.strength = (float)(ramp(0.0, 0.1, f) * ramp(lasts, 0.8 * lasts, f));
            v.spin = (float)turned(t * 2.6e-5 * (v.lat > 0 ? -1.0 : 1.0));
            w.vortex[n++] = v;
        }
    // Outbreaks. The first is a great one, which comes every few years and fills its belt within two
    // months; the others are thunderstorms of some days.
    for (int k = 0; k < PLUMES; k++) {
        const bool big = k == 0;
        Turn u(b, 3, k, t, big ? 1100.0 * DAY : (ice ? 3.0 : 13.0) * DAY);
        if (!u.dice.chance(big ? (ice ? 0.35 : 0.75) : 0.8)) continue;
        Plume& p = w.plume[k];
        const double age = (u.age - u.dice.uniform() * 0.3 * u.span) / DAY; // days
        if (age <= 0.0) continue;
        p.lat = (u.dice.chance(0.5) ? 1.0 : -1.0) * (big ? u.dice.range(0.15, 0.7) : u.dice.range(0.1, 0.9));
        const double lon0 = u.dice.uniform() * TAU, shear = jet(b, p.lat + 0.05) - jet(b, p.lat - 0.05), dir = shear >= 0 ? 1.0 : -1.0;
        // (The head is rooted in the slow depths and lags behind the clouds around it.)
        p.lon = lon0 + turned(t * jet(b, p.lat)) - dir * age * DAY * 3.0e-7;
        if (big) {
            p.fresh = (float)(ramp(0.0, 1.5, age) * ramp(75.0, 50.0, age));
            p.wake = (float)(dir * std::min(0.02 + 0.105 * age, TAU));
            p.width = (float)(0.022 + 0.05 * ramp(0.0, 25.0, age));
            p.strength = (float)(ramp(0.0, 1.0, age) * ramp(260.0, 90.0, age));
        } else {
            const double lasts = (ice ? 1.6 : 5.0) * u.dice.range(0.6, 1.3);
            p.fresh = (float)(ramp(0.0, 0.25, age) * ramp(0.7 * lasts, 0.4 * lasts, age));
            p.wake = (float)(dir * (0.012 + 0.035 * age));
            p.width = (float)(u.dice.range(0.008, 0.016) * (0.5 + 0.5 * ramp(0.0, 0.3 * lasts, age)));
            p.strength = (float)(ramp(0.0, 0.2, age) * ramp(lasts, 0.55 * lasts, age));
        }
    }
    // The poles: a ring of cyclones that push each other about and creep round it, or a six-sided jet.
    const double seed = (double)(b.surf.seed % 1000) * 0.0137;
    for (int s = 0; s < 2; s++) {
        const double pole = s == 0 ? 1.0 : -1.0;
        double x = seed * 3.77 + 0.25 * pole;
        w.hexagon[s] = x - std::floor(x) > 0.5;
        w.hexTurn[s] = (float)(turned(t * 5.5e-8 * pole) + 0.012 * std::sin(TAU * t / (31.0 * DAY)));
        x = seed * 7.31;
        const int ring = 5 + (int)((x - std::floor(x)) * 4.0);
        w.cyclones[s] = std::min(ring + 1, CYCLONES);
        for (int i = 0; i < w.cyclones[s]; i++) {
            const bool middle = i == w.cyclones[s] - 1;
            const double az = TAU * i / (w.cyclones[s] - 1) + turned(t * 1.1e-7 * pole) + 0.07 * std::sin(TAU * t / ((23.0 + 5.0 * i) * DAY) + i * 1.7);
            const double off = middle ? 0.012 * std::sin(TAU * t / (47.0 * DAY)) : 0.155 + 0.009 * std::sin(TAU * t / ((31.0 + 4.0 * i) * DAY) + i * 2.3);
            const double size = (middle ? 0.07 : 0.062) * (1.0 + 0.08 * std::sin(TAU * t / ((120.0 + 17.0 * i) * DAY) + i));
            w.cyclone[s][i] = vec4((float)(off * std::cos(az)), (float)(off * std::sin(az)), (float)size, (float)turned(t * 1.1e-5 * pole * (1.0 + 0.2 * i)));
        }
    }
    w.murkTurn = (float)turned(t * 1.6e-6);
    w.belts = (float)std::fmod(t / YEAR, 4096.0);
    return w;
}

double cloudUnit(const Body& b) { return std::clamp(b.atm.scaleHeightR, 15000.0, 60000.0); }
double lowest(const Body& b) { return -3.7 * cloudUnit(b); }
double nearness(const Body& b, double altitude) { return 1.0 - ramp(100.0, 130.0, altitude / cloudUnit(b)); }

void cells(const Body& b, double t, const dvec3& at, double reach, std::vector<Cell>& out) {
    out.clear();
    const double unit = cloudUnit(b) / 27000.0, size = 620000.0 * unit / b.radius, SLOT = 10.0 * 3600.0;
    const double lat0 = std::asin(std::clamp(at.z, -1.0, 1.0)), lon0 = std::atan2(at.y, at.x), far = reach / b.radius;
    const Weather w = weather(b, t);
    for (int64_t y = (int64_t)std::floor((lat0 - far) / size); y <= (int64_t)std::floor((lat0 + far) / size); y++) {
        const double la = (y + 0.5) * size;
        if (std::abs(la) > 1.45) continue;
        // (Each row goes with its jet.)
        const double wide = size / std::cos(la), drift = turned(t * jet(b, la)), span = std::min(far / std::cos(la), PI);
        // Dark belts are where warm air wells up.
        const double belt = 1.0 - ramp(-0.2, 0.3, band(b, std::clamp((int)std::floor(bandAt(b, la)), 0, BANDS - 1), t).high);
        for (int64_t x = (int64_t)std::floor((lon0 - drift - span) / wide); x <= (int64_t)std::floor((lon0 - drift + span) / wide); x++) {
            const int64_t round_ = (int64_t)std::llround(TAU / wide), col = ((x % round_) + round_) % round_;
            for (int64_t slot = (int64_t)std::floor(t / SLOT) - 1; slot <= (int64_t)std::floor(t / SLOT); slot++) {
                Rng r(hashCombine(b.surf.seed, 0xCE11ull + (uint64_t)slot, hashCombine((uint64_t)y, (uint64_t)col)));
                const double dice = r.uniform(), birth = (slot + r.uniform()) * SLOT, life = r.range(4.5, 10.0) * 3600.0, a = (t - birth) / life;
                const double lat = la + r.range(-0.42, 0.42) * size, lon = (x + 0.5 + r.range(-0.42, 0.42)) * wide + drift;
                double odds = 0.1 + 0.42 * belt, power = r.range(0.45, 1.0);
                for (const Plume& p : w.plume)
                    if (p.fresh > 0.1f && std::abs(lat - p.lat) < 3.0 * p.width && std::abs(std::remainder(lon - p.lon, TAU)) * std::cos(lat) < 5.0 * p.width) odds = 0.95, power = 1.0;
                if (dice > odds || a <= 0.0 || a >= 1.0) continue;
                Cell c;
                c.dir = dvec3(std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat));
                if (glm::length(c.dir - at) > far) continue;
                c.radius = (float)((26000.0 + 36000.0 * r.uniform()) * unit * (0.6 + 0.4 * power) * (0.5 + 0.5 * ramp(0.0, 0.3, a)));
                c.tower = (float)(power * ramp(0.0, 0.32, a) * ramp(0.97, 0.68, a));
                c.anvil = (float)(power * ramp(0.24, 0.5, a) * ramp(1.0, 0.76, a));
                c.anvilRadius = (float)(c.radius * (1.4 + 3.4 * ramp(0.24, 0.72, a)));
                c.seed = (float)r.uniform();
                c.age = a;
                out.push_back(c);
            }
        }
    }
    std::sort(out.begin(), out.end(), [&](const Cell& p, const Cell& q) { return glm::length2(p.dir - at) < glm::length2(q.dir - at); });
}

}
