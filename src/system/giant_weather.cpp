#include "system/giant_weather.h"
#include "system/body.h"
#include "core/rng.h"
#include <cmath>

using namespace units;

namespace giants {

static constexpr double DAY = 86400.0, YEAR = 365.25 * DAY, TAU = 2.0 * PI;

double jet(const Body& b, double lat) { return 4e-6 * (std::sin(lat * b.surf.bandCount * 0.5) * 0.6 + 0.4 * std::sin(lat * 3.1)); }

static double ramp(double a, double c, double x) { return smoothstepd(a, c, x); }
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

}
