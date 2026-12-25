#include "system/small_bodies.h"
#include "system/stability.h"
#include "core/rng.h"
#include "core/log.h"
#include "core/jobs.h"
#include "universe/names.h"
#include <algorithm>
#include <atomic>
#include <cmath>

using namespace units;

// ---------------- Two-body motion ----------------

static void stumpff(double z, double& c2, double& c3) {
    if (z > 1e-4) {
        double s = std::sqrt(z);
        c2 = (1.0 - std::cos(s)) / z;
        c3 = (s - std::sin(s)) / (z * s);
    } else if (z < -1e-4) {
        double s = std::sqrt(-z);
        c2 = (1.0 - std::cosh(s)) / z;
        c3 = (std::sinh(s) - s) / (-z * s);
    } else {
        c2 = 0.5 - z / 24.0 + z * z / 720.0;
        c3 = 1.0 / 6.0 - z / 120.0 + z * z / 5040.0;
    }
}

void keplerDrift(double mu, dvec3& r, dvec3& v, double dt) {
    double r0 = glm::length(r);
    if (dt == 0.0 || r0 <= 0.0) return;
    const double sm = std::sqrt(mu), rv = glm::dot(r, v) / sm, alpha = 2.0 / r0 - glm::dot(v, v) / mu;
    if (alpha > 0.0) dt = std::remainder(dt, TAU / (sm * alpha * std::sqrt(alpha))); // (whole turns change nothing)
    const double target = sm * dt;
    // Universal variable, by Laguerre's method, which finds its way from any start.
    double x = std::abs(target) < 0.2 * r0 * std::sqrt(r0) ? target / r0 : alpha > 0.0 ? target * alpha : 0.0;
    if (x == 0.0) { // a hyperbola, far along it
        double A = -1.0 / std::min(alpha, -1e-30), way = dt < 0 ? -1.0 : 1.0;
        double q = 2.0 * std::abs(target) / (A * std::max(rv * way + std::sqrt(A) * (1.0 - r0 * alpha), 1e-12));
        x = way * std::sqrt(A) * std::log(std::max(q, 1.1));
    }
    double c2 = 0.5, c3 = 1.0 / 6.0;
    for (int it = 0; it < 40; it++) {
        double z = alpha * x * x;
        stumpff(z, c2, c3);
        double F = rv * x * x * c2 + (1.0 - alpha * r0) * x * x * x * c3 + r0 * x - target;
        double F1 = rv * x * (1.0 - z * c3) + (1.0 - alpha * r0) * x * x * c2 + r0;
        double F2 = rv * (1.0 - z * c2) + (1.0 - alpha * r0) * x * (1.0 - z * c3);
        double root = std::sqrt(std::abs(16.0 * F1 * F1 - 20.0 * F * F2));
        double dx = 5.0 * F / (F1 + (F1 < 0 ? -root : root));
        x -= dx;
        if (std::abs(dx) <= 1e-14 * std::abs(x)) break;
    }
    stumpff(alpha * x * x, c2, c3);
    double f = 1.0 - x * x * c2 / r0, g = dt - x * x * x * c3 / sm;
    dvec3 r1 = r * f + v * g;
    double rl = glm::length(r1);
    double fd = sm / (rl * r0) * (alpha * x * x * x * c3 - x), gd = 1.0 - x * x * c2 / rl;
    v = r * fd + v * gd;
    r = r1;
}

double cometActivity(double irradiance) {
    double s = irradiance / 1361.0;
    return std::pow(s, 1.7) / (1.0 + std::pow(0.14 / std::max(s, 1e-9), 4.0));
}

// ---------------- Where they are ----------------

static dvec3 randomDir(Rng& r) { return glm::normalize(dvec3(r.normal(), r.normal(), r.normal())); }

// Orbital elements to position and velocity; tau: time since the pericentre (s).
static void place(double mu, double a, double e, double inc, double lan, double argp, double tau, dvec3& r, dvec3& v) {
    dquat q = glm::angleAxis(lan, dvec3(0, 0, 1)) * glm::angleAxis(inc, dvec3(1, 0, 0)) * glm::angleAxis(argp, dvec3(0, 0, 1));
    double p = a * (1.0 - e);
    r = q * dvec3(p, 0, 0);
    v = q * dvec3(0, std::sqrt(mu * (1.0 + e) / p), 0);
    keplerDrift(mu, r, v, tau);
}

namespace {
enum class Stuff { Carbon, Stone, Metal, Ice, Comet };

struct Maker {
    StarSystem& sys;
    const SmallSetup& s;
    Rng rng;
    int number = 1; // of the next asteroid

    double teq(double aAU) const { return 278.6 * std::pow(std::max(s.lum, 1e-6), 0.25) / std::sqrt(std::max(aAU, 1e-3)); }

    // Everything but the orbit.
    Body make(uint64_t id, double radius, Stuff stuff, double aAU) {
        Rng q(id);
        Body b;
        b.small = true;
        b.id = id;
        b.type = stuff == Stuff::Comet ? BodyType::Comet : BodyType::Asteroid;
        b.radius = radius;
        const double rho = stuff == Stuff::Comet ? 520.0 : stuff == Stuff::Ice ? 1200.0 : stuff == Stuff::Carbon ? 1500.0 : stuff == Stuff::Metal ? 3800.0 : 2600.0;
        b.mass = 4.0 / 3.0 * PI * radius * radius * radius * rho;
        b.temperature = teq(aAU);
        // Its own weight rounds a body several hundred kilometres across; smaller ones keep
        // whatever shape collisions left them.
        const double odd = std::clamp(1.15 - radius / 330e3, 0.06, 1.0);
        double ab = 1.0 - odd * q.range(0.08, 0.42), bc = 1.0 - odd * q.range(0.05, 0.30);
        dvec3 ax(1.0, ab, ab * bc);
        ax /= std::cbrt(ax.x * ax.y * ax.z);
        b.shapeAxes = vec3(ax);
        b.lumpy = (float)odd;
        // Two that touched and stuck.
        if (radius < 40e3 && q.chance(stuff == Stuff::Comet ? 0.45 : 0.14)) {
            b.lobe = (float)q.range(0.55, 0.95);
            b.shapeAxes = vec3(1.0f, (float)q.range(0.85, 1.0), (float)q.range(0.72, 0.95));
        }
        // Spin: never faster than a loose heap of rubble can bear; some, not yet settled
        // since the last blow, tumble.
        b.rotPeriod = 3600.0 * (radius > 200.0 ? q.logUniform(3.2, 32.0) : q.logUniform(0.3, 8.0)) * (q.chance(0.5) ? 1 : -1);
        b.rotPhase = q.uniform() * TAU;
        dvec3 axis = randomDir(q);
        b.axisFrame = glm::quat_cast(basisFromZ(axis));
        b.spinAxis = axis;
        if (radius < 30e3 && q.chance(stuff == Stuff::Comet ? 0.35 : 0.2)) {
            b.tumblePeriod = std::abs(b.rotPeriod) * q.range(1.4, 4.0);
            b.rotPeriod *= 2.0;
            b.tumbleAxis = glm::normalize(axis + randomDir(q) * 0.7);
        }
        SurfaceParams& f = b.surf;
        f.seed = (uint32_t)q.next();
        f.plates = 4;
        f.mountainHeight = (float)q.range(3000, 6500);
        f.craterDensity = stuff == Stuff::Comet ? (float)q.range(0.05, 0.2) : (float)q.range(0.55, 1.0);
        f.erosion = 0;
        f.hills = (float)q.range(0.2, 0.6);
        f.plateaus = f.terraces = f.volcanoes = 0;
        f.meanTempC = (float)(b.temperature - 273.15);
        f.tempRangeC = 70;
        auto tint = [&](vec3 c, float amt) { return glm::clamp(c * vec3((float)q.range(1 - amt, 1 + amt), (float)q.range(1 - amt, 1 + amt), (float)q.range(1 - amt, 1 + amt)), vec3(0.0f), vec3(1.0f)); };
        switch (stuff) {
        case Stuff::Carbon: f.rockColor = tint(vec3(0.115f, 0.108f, 0.10f), 0.12f); b.albedo = 0.06; b.stuff = "Dark, carbon-rich rock"; break;
        case Stuff::Stone: f.rockColor = tint(vec3(0.37f, 0.30f, 0.23f), 0.14f); b.albedo = 0.2; b.stuff = "Stony"; break;
        case Stuff::Metal: f.rockColor = tint(vec3(0.33f, 0.31f, 0.29f), 0.08f); b.albedo = 0.16; b.stuff = "Iron and nickel"; break;
        case Stuff::Ice: f.rockColor = tint(vec3(0.42f, 0.33f, 0.27f), 0.18f); b.albedo = 0.12; b.stuff = "Ice, reddened by cosmic rays"; break;
        case Stuff::Comet: f.rockColor = tint(vec3(0.085f, 0.078f, 0.07f), 0.1f); b.albedo = 0.04; f.iceCap = (float)q.range(0.3, 1.0); b.stuff = "Ice and dust under a dark crust"; break;
        }
        f.rockColor2 = f.rockColor * (float)q.range(0.6, 0.8);
        f.sandColor = f.rockColor * 1.2f;
        return b;
    }

    void orbit(Body& b, int parent, double mu, double a, double e, double inc, double lan, double argp, double tau, const dquat& frame) {
        dvec3 r, v;
        place(mu, a, e, inc, lan, argp, tau, r, v);
        dvec3 p0(0.0), v0(0.0);
        if (parent >= 0) p0 = sys.bodies[parent].pos, v0 = sys.bodies[parent].vel;
        else { // round both stars
            double M = 0;
            for (int k = 0; k < 2; k++) p0 += sys.bodies[k].pos * sys.bodies[k].mass, v0 += sys.bodies[k].vel * sys.bodies[k].mass, M += sys.bodies[k].mass;
            p0 /= M, v0 /= M;
        }
        b.pos = p0 + frame * r;
        b.vel = v0 + frame * v;
        b.parent = parent;
        b.sma = a;
        b.ecc = e;
        b.inc = inc;
        b.level = parent >= 0 && sys.bodies[parent].type != BodyType::Star ? 2 : 1;
    }

    Stuff asteroidStuff(Rng& q, double aAU) {
        // Stony ones where it is warm, dark ones farther out.
        double cold = std::clamp((aAU / s.frost - 0.55) / 0.6, 0.0, 1.0);
        if (q.chance(0.08)) return Stuff::Metal;
        return q.chance(0.2 + 0.7 * cold) ? Stuff::Carbon : Stuff::Stone;
    }
};
} // namespace

// A swarm keeps out of step with the giant that stirs it: these are the orbits which
// come round a whole number of times to a few of its own (Kirkwood's gaps).
static bool inBeltGap(double a, double aGiant) {
    if (aGiant <= 0) return false;
    for (double f : {0.3968, 0.4807, 0.5429, 0.5682, 0.6300})
        if (std::abs(a / aGiant - f) < 0.0065 * (f > 0.6 ? 1.6 : 1.0)) return true;
    return false;
}

void addSmallBodies(StarSystem& sys, const SmallSetup& s) {
    Maker mk{sys, s, Rng(hashCombine(sys.star.id, 0xA57E701Dull))};
    Rng& r = mk.rng;
    const int star = s.circumbinary ? -1 : 0;
    const double mu = G * s.starMass, rs = std::sqrt(std::max(s.lum, 1e-4)); // (AU where the sunlight is the Earth's)
    const double starR = sys.bodies[0].radius / AU;
    std::vector<int> planets, regular(sys.bodies.size(), 0);
    std::vector<double> farMoon(sys.bodies.size(), 0.0);
    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (b.type != BodyType::Star && b.level == 1) planets.push_back((int)i);
        if (b.level == 2) regular[b.parent]++, farMoon[b.parent] = std::max(farMoon[b.parent], b.sma);
    }
    std::sort(planets.begin(), planets.end(), [&](int a, int b) { return sys.bodies[a].sma < sys.bodies[b].sma; });
    auto isGiant = [&](int i) { return sys.bodies[i].type == BodyType::GasGiant || sys.bodies[i].type == BodyType::IceGiant; };

    // ---- Irregular moons: passers-by that were caught, far out on long, tilted orbits, most
    // of them going round the wrong way; often in families, the pieces of one that broke up.
    const size_t big = sys.bodies.size();
    for (int pi : planets) {
        const Body P = sys.bodies[pi];
        Rng q(hashCombine(P.id, 0x1223E6ull));
        const double hill = stability::hill(P.sma, P.mass, s.starMass), room = 0.72 * hill * stability::moon(P.ecc, 0.02, false);
        int count = regular[pi];
        auto add = [&](Body b) {
            b.name = P.name + " " + romanNumeral(++count);
            b.group = "Moon of " + P.name;
            sys.bodies.push_back(b);
        };
        if (isGiant(pi)) {
            const double lo = std::max({0.08 * hill, farMoon[pi] * 1.6, P.radius * 20.0}), hi = 0.62 * hill;
            int left = P.type == BodyType::GasGiant ? q.irange(24, 64) : q.irange(8, 26);
            for (int g = 0; left > 0 && lo < hi * 0.8; g++) {
                const bool back = q.chance(0.62);
                const double e = q.range(0.1, back ? 0.42 : 0.3), most = std::min(hi, 0.8 * hill * stability::moon(P.ecc, e + 0.03, back)); // (those that go the wrong way hold on farther out)
                if (most < lo * 1.05) { left--; continue; }
                const double a = q.range(lo, most), inc = (back ? q.range(138, 174) : q.range(24, 55)) * PI / 180.0;
                const double lan = q.uniform() * TAU, peri = q.uniform() * TAU;
                int n = std::min(left, q.chance(0.55) ? q.irange(2, 9) : 1);
                left -= n;
                const double R0 = q.logUniform(n > 1 ? 15e3 : 2e3, 95e3);
                const Stuff what = P.sma / AU > s.frost * 3.0 ? Stuff::Ice : Stuff::Carbon;
                for (int k = 0; k < n; k++) {
                    Body m = mk.make(hashCombine(P.id, 0x9000 + (uint64_t)g * 16 + k), k ? R0 * q.range(0.12, 0.45) : R0, what, P.sma / AU);
                    m.smallKind = SmallKind::IrregularMoon;
                    double ak = a * q.range(0.97, 1.03), mup = P.gm();
                    double per = TAU * std::sqrt(ak * ak * ak / mup);
                    mk.orbit(m, pi, mup, ak, std::clamp(e + q.range(-0.03, 0.03), 0.02, 0.6), inc + q.range(-0.03, 0.03), lan + q.range(-0.3, 0.3), peri + q.range(-0.5, 0.5),
                             std::fmod(q.uniform() * per + s.t, per), s.rot);
                    add(m);
                }
            }
            // Shepherds of the rings, and lumps too close in to have grown.
            int n = P.rings ? q.irange(2, 4) : q.irange(1, 3);
            for (int k = 0; k < n; k++) {
                double a = (P.rings ? P.ringOuter * (1.03 + 0.055 * k) : P.radius * (1.9 + 0.35 * k)) * q.range(1.0, 1.02);
                if ((farMoon[pi] > 0 && a > farMoon[pi]) || a > room) break; // (farther out, close to a star, it would soon fall)
                Body m = mk.make(hashCombine(P.id, 0x9800 + (uint64_t)k), q.logUniform(12e3, 85e3), P.sma / AU > s.frost ? Stuff::Ice : Stuff::Stone, P.sma / AU);
                m.smallKind = SmallKind::InnerMoon;
                double per = TAU * std::sqrt(a * a * a / P.gm());
                mk.orbit(m, pi, P.gm(), a, 0.003, 0.002, 0, 0, std::fmod(q.uniform() * per + s.t, per), P.axisFrame);
                m.tumblePeriod = 0;
                m.tidallyLocked = true;
                m.rotPeriod = per;
                m.axisFrame = P.axisFrame;
                m.spinAxis = P.spinAxis;
                dvec3 lx = glm::inverse(m.axisFrame) * glm::normalize(sys.bodies[pi].pos - m.pos);
                m.rotPhase = std::atan2(lx.y, lx.x) - std::fmod(TAU * s.t / per, TAU);
                add(m);
            }
            // Some share the orbit of a larger moon, a sixth of the way round before or behind it, and stay there.
            for (size_t i = 0; i < big; i++) {
                const Body M = sys.bodies[i];
                if (M.parent != pi || M.level != 2 || !q.chance(0.22)) continue;
                const dvec3 x = M.pos - P.pos, u = M.vel - P.vel, axis = glm::normalize(glm::cross(x, u));
                for (int side : {1, -1}) {
                    if (side < 0 && !q.chance(0.5)) continue;
                    Body m = mk.make(hashCombine(P.id, 0x9C00 + (uint64_t)i * 2 + (side > 0)), q.logUniform(4e3, std::min(30e3, 0.12 * M.radius)), P.sma / AU > s.frost ? Stuff::Ice : Stuff::Stone, P.sma / AU);
                    m.smallKind = SmallKind::InnerMoon;
                    const dquat turn = glm::angleAxis(side * PI / 3.0, axis);
                    m.pos = P.pos + turn * x;
                    m.vel = P.vel + turn * u;
                    m.parent = pi;
                    m.level = 2;
                    m.sma = M.sma, m.ecc = M.ecc, m.inc = M.inc;
                    m.inStep = std::string("1:1 with ") + M.name + (side > 0 ? ", ahead of it" : ", behind it");
                    add(m);
                }
            }
        } else if (q.chance(regular[pi] ? 0.3 : 0.65)) {
            // Like Phobos and Deimos.
            int n = q.irange(1, 2);
            double a = P.radius * q.range(2.8, 6.0);
            for (int k = 0; k < n; k++, a *= q.range(2.2, 3.2)) {
                if (a > std::min(room, 0.3 * hill) || (farMoon[pi] > 0 && a > 0.33 * farMoon[pi])) break;
                Body m = mk.make(hashCombine(P.id, 0x9900 + (uint64_t)k), q.logUniform(3.5e3, 16e3), Stuff::Carbon, P.sma / AU);
                m.smallKind = SmallKind::InnerMoon;
                double per = TAU * std::sqrt(a * a * a / P.gm());
                mk.orbit(m, pi, P.gm(), a, q.range(0.0, 0.02), q.rayleigh(0.02), q.uniform() * TAU, q.uniform() * TAU, std::fmod(q.uniform() * per + s.t, per), P.axisFrame);
                m.tumblePeriod = 0;
                m.tidallyLocked = true;
                m.rotPeriod = per;
                m.axisFrame = P.axisFrame;
                m.spinAxis = P.spinAxis;
                dvec3 lx = glm::inverse(m.axisFrame) * glm::normalize(sys.bodies[pi].pos - m.pos);
                m.rotPhase = std::atan2(lx.y, lx.x) - std::fmod(TAU * s.t / per, TAU);
                add(m);
            }
        }
    }

    const double last = planets.empty() ? 0.0 : sys.bodies[planets.back()].sma / AU;
    // ---- Comets: some come round every few years, kept in by a giant; others drop in from
    // the far edge of the system, from any side, once in many thousand years.
    int nShort = r.irange(2, 5), nLong = r.irange(1, 3);
    for (int k = 0; k < nShort + nLong; k++) {
        const bool lng = k >= nShort;
        uint64_t id = hashCombine(sys.star.id, 0xC0000 + (uint64_t)k);
        Rng q(id);
        double per = std::max((lng ? q.range(0.12, 1.1) : q.range(0.3, 1.7)) * rs, 6.0 * starR);
        double out = lng ? q.logUniform(150.0, 2500.0) * std::max(rs, 0.3) : std::max(last, 3.0 * rs) * q.range(0.85, 1.6);
        out = std::min(std::max(out, per * 3.0), s.limit);
        if (out < per * 1.8) continue; // (no room for so long an orbit beside a second star)
        double a = 0.5 * (per + out), e = 1.0 - per / a;
        Body b = mk.make(id, q.logUniform(0.7e3, lng ? 14e3 : 6e3), Stuff::Comet, a);
        b.smallKind = lng ? SmallKind::LongComet : SmallKind::Comet;
        b.group = "Comets";
        b.name = (lng ? "C/" : std::to_string(k + 1) + "P/") + makeName(id ^ 0x4E414D45ull, 2, 3);
        b.active = q.logUniform(0.25, 1.4);
        double P = TAU * std::sqrt(a * a * a * AU * AU * AU / mu), scale = DAY * std::pow(std::max(rs, 0.05), 1.5);
        // One of either kind is on a visit when the clock starts; the rest are anywhere.
        double tau = k == 0 ? q.range(-45.0, 30.0) * scale : k == nShort ? q.range(-60.0, 70.0) * scale : lng ? q.range(-900.0, 400.0) * scale : q.uniform() * P;
        double inc = lng ? std::acos(q.range(-1.0, 1.0)) : std::min(q.rayleigh(0.2), 0.7);
        mk.orbit(b, star, mu, a * AU, e, inc, q.uniform() * TAU, q.uniform() * TAU, tau + s.t, s.rot);
        sys.bodies.push_back(b);
    }
    // ---- Belts: where a giant kept a planet from forming, and beyond the last planet.
    int giant = -1;
    for (int i : planets)
        if (giant < 0 && isGiant(i) && sys.bodies[i].sma / AU > 0.6 * s.frost) giant = i;
    auto asteroid = [&](const std::string& group, SmallKind kind, double R, Stuff what, double a, double e, double inc, double lan, double peri, double tau) {
        Body b = mk.make(hashCombine(sys.star.id, 0xA0000 + (uint64_t)mk.number), R, what, a);
        b.smallKind = kind;
        b.group = group;
        b.name = "(" + std::to_string(mk.number) + ") " + makeName(b.id ^ 0x4E414D45ull, 2, 3);
        mk.number++;
        mk.orbit(b, star, mu, a * AU, e, inc, lan, peri, tau, s.rot);
        sys.bodies.push_back(b);
    };
    // Every member is a body of its own, with its place in the gravity of all the others: a belt
    // has as many as can be followed. A few large ones, many small ones.
    auto sizeOf = [&](int k, int n, double Rmax) { return std::max(Rmax * std::pow(1.0 + k, -0.52) * r.range(0.85, 1.15), 0.4e3) * (k > n / 2 ? r.range(0.25, 1.0) : 1.0); };
    auto belt = [&](const std::string& name, SmallKind kind, double lo, double hi, int members, double Rmax, double eMean, double incMean, double aGiant) {
        hi = std::min(hi, s.limit);
        if (lo * 1.08 > hi) return false;
        sys.bodies.reserve(sys.bodies.size() + members + 64);
        for (int k = 0; k < members; k++) {
            double a = 0;
            for (int tr = 0; tr < 40; tr++) {
                // (Thinning out towards the edges.)
                a = lerpd(lo, hi, lerpd(r.uniform(), 0.5 * (r.uniform() + r.uniform()), 0.6));
                if (!inBeltGap(a, aGiant)) break;
            }
            double per = TAU * std::sqrt(a * a * a * AU * AU * AU / mu);
            asteroid(name, kind, sizeOf(k, members, Rmax), kind == SmallKind::Distant ? Stuff::Ice : mk.asteroidStuff(r, a), a, std::min(r.rayleigh(eMean), 0.35), std::min(r.rayleigh(incMean), 0.7),
                     r.uniform() * TAU, r.uniform() * TAU, std::fmod(r.uniform() * per + s.t, per));
        }
        return true;
    };
    double beltIn = 0;
    if (giant >= 0) {
        const double aG = sys.bodies[giant].sma / AU;
        // The widest stretch no planet sweeps clear.
        double lo = 0.40 * aG, hi = 0.66 * aG, bestLo = 0, bestHi = 0, from = lo;
        for (int i : planets) {
            const Body& p = sys.bodies[i];
            double a = p.sma / AU, w = std::max(9.0 * std::cbrt(p.mass / (3.0 * s.starMass)), 0.06) * a;
            if (i == giant || a + w < lo || a - w > hi) continue;
            if (a - w > from && (a - w) / from > bestHi / std::max(bestLo, 1e-9)) bestLo = from, bestHi = a - w;
            from = std::max(from, a + w);
        }
        if (hi > from && (bestLo <= 0 || hi / from > bestHi / bestLo)) bestLo = from, bestHi = hi;
        if (bestLo > 0 && bestHi / bestLo > 1.12) {
            if (belt("Main belt", SmallKind::Belt, bestLo, bestHi, r.irange(1300, 2000), r.range(150e3, 480e3), 0.11, 0.12, aG)) beltIn = bestLo;
        }
        // Trojans, sixty degrees ahead of a giant and behind it.
        for (int i : planets) {
            const Body P = sys.bodies[i];
            if (!isGiant(i) || P.mass < 30.0 * M_EARTH || P.sma / AU < 0.3 * s.frost || !r.chance(0.7)) continue;
            const double aP = P.sma / AU, n = std::sqrt(mu / (P.sma * P.sma * P.sma));
            // Where the giant is on its way round, in the plane of the system.
            dvec3 rel = glm::inverse(s.rot) * (P.pos - (star >= 0 ? sys.bodies[0].pos : dvec3(0.0)));
            const double lon = std::atan2(rel.y, rel.x);
            for (int side = 1; side >= -1; side -= 2) {
                const int members = r.irange(110, 240);
                for (int k = 0; k < members; k++) {
                    double off = r.normal() * 0.15, peri = r.uniform() * TAU, ahead = lon + side * PI / 3.0 + off + 0.25 * off * std::abs(off) * side, lan = r.uniform() * TAU;
                    asteroid("Trojans of " + P.name, SmallKind::Trojan, sizeOf(k, members, 110e3), Stuff::Carbon, aP * r.range(0.997, 1.003), std::min(r.rayleigh(0.04), 0.12), std::min(r.rayleigh(0.15), 0.5),
                             lan, peri, std::remainder(ahead - lan - peri, TAU) / n);
                }
            }
        }
        if (last * 1.3 < s.outer * 1.6) belt("Outer belt", SmallKind::Distant, last * 1.3, last * 1.75, r.irange(700, 1100), r.range(250e3, 620e3), 0.09, 0.10, 0);
    } else if (r.chance(planets.empty() ? 0.5 : 0.85)) {
        // No giant to herd them: rubble where the planets end.
        double lo = planets.empty() ? s.frost * 0.7 : last * 1.32;
        if (belt("Belt", SmallKind::Belt, lo, lo * r.range(1.45, 1.9), r.irange(1200, 1900), r.range(120e3, 420e3), 0.09, 0.11, 0)) beltIn = lo;
    }
    // ---- Strays among the inner planets.
    if (beltIn > 0) {
        int n = r.irange(15, 40);
        for (int k = 0; k < n; k++) {
            double a = r.range(0.45, 0.85) * beltIn, e = std::clamp(beltIn * r.range(0.9, 1.15) / a - 1.0, 0.1, 0.75);
            if (a * (1.0 - e) < 5.0 * starR) continue;
            double per = TAU * std::sqrt(a * a * a * AU * AU * AU / mu);
            asteroid("Strays among the planets", SmallKind::Stray, r.logUniform(0.25e3, 9e3), mk.asteroidStuff(r, a), a, e, r.rayleigh(0.14), r.uniform() * TAU, r.uniform() * TAU, std::fmod(r.uniform() * per + s.t, per));
        }
    }

    LOGI("%s: %zu small bodies", sys.star.name().c_str(), sys.bodies.size() - big);
}

// ---------------- How they move ----------------

// The path of the heavy bodies over the steps of one advance().
struct StarSystem::Track {
    std::vector<int> heavy;
    std::vector<dvec3> pos, vel; // [step * heavy.size() + k], steps + 1 of them
    std::vector<double> bulge;   // J2 times the radius squared (0: none)
    std::vector<dvec3> axis;
    std::vector<double> gm, radius, reach; // reach: within it a passer-by feels it as strongly as its own star
    int steps = 0;
    double h = 0;
    const dvec3& p(int s, size_t k) const { return pos[(size_t)s * heavy.size() + k]; }
    const dvec3& v(int s, size_t k) const { return vel[(size_t)s * heavy.size() + k]; }
};

void StarSystem::advanceSmall(const Track& T, const std::vector<int>& small) {
    const size_t H = T.heavy.size();
    std::atomic<bool> changed{false};
    // Where a heavy body was a part u (0..1) of the way through step s.
    auto between = [&](int s, double u, size_t k) {
        double u2 = u * u, u3 = u2 * u;
        return T.p(s, k) * (2 * u3 - 3 * u2 + 1) + T.v(s, k) * (T.h * (u3 - 2 * u2 + u)) + T.p(s + 1, k) * (3 * u2 - 2 * u3) + T.v(s + 1, k) * (T.h * (u3 - u2));
    };
    auto one = [&](int si) {
        Body& b = bodies[small[si]];
        int par = 0; // (round two stars at once: the first will do to find what lies inside)
        for (size_t k = 0; k < H; k++)
            if (T.heavy[k] == b.parent) par = (int)k;
        dvec3 x = b.pos, v = b.vel;
        static thread_local std::vector<char> in;
        static thread_local std::vector<dvec3> at;
        in.resize(H), at.resize(H);
        // Everything's pull, in steps as fine as the nearest body calls for.
        auto direct = [&](int s) {
            double need = 1e300;
            for (size_t k = 0; k < H; k++) {
                double d2 = glm::length2(T.p(s, k) - x);
                if (d2 < T.radius[k] * T.radius[k]) return (int)k;
                need = std::min(need, d2 * std::sqrt(d2) / T.gm[k]);
            }
            int n = (int)std::clamp(std::ceil(std::abs(T.h) / (0.03 * std::sqrt(need))), 1.0, 200.0);
            double h = T.h / n;
            auto pull = [&](double u) {
                dvec3 a(0.0);
                for (size_t k = 0; k < H; k++) {
                    dvec3 d = between(s, u, k) - x;
                    double r2 = glm::dot(d, d);
                    a += d * (T.gm[k] / (r2 * std::sqrt(r2)));
                }
                return a;
            };
            dvec3 a = pull(0.0);
            for (int i = 0; i < n; i++) {
                v += a * (h * 0.5);
                x += v * h;
                a = pull((i + 1.0) / n);
                v += a * (h * 0.5);
            }
            return -1;
        };
        // Otherwise along its orbit, nudged every so often by what bends it (Wisdom and
        // Holman's way): exact while it is left alone, however long the step. The orbit is
        // round the common centre of all that circles well inside of it: round the star alone,
        // it would feel the star swing to and fro with every planet close to it.
        double r = glm::length(x - T.p(0, par)), dyn = TAU * std::sqrt(r * r * r / T.gm[par]);
        double pace = dyn / 40.0;
        for (size_t k = 0; k < H; k++) {
            // Two stars, or a planet with a large moon, pull unevenly as they turn: keep up with that.
            double q = glm::length(T.p(0, k) - T.p(0, par));
            if ((int)k == par || q > 0.45 * r) continue;
            double uneven = T.gm[k] / (T.gm[k] + T.gm[par]) * (q / r) * (q / r);
            if (uneven > 1e-5) pace = std::min(pace, TAU * std::sqrt(q * q * q / (T.gm[k] + T.gm[par])) / 14.0);
        }
        const int every = std::clamp((int)(pace / std::abs(T.h)), 1, T.steps);
        const int parts = (int)std::clamp(std::ceil(std::abs(T.h) * 60.0 / dyn), 1.0, 12.0); // (a tight orbit: several to a step)
        int hit = -1;
        for (int s = 0; s < T.steps && hit < 0;) {
            const int n = std::min(every, T.steps - s);
            const double r2 = glm::length2(x - T.p(s, par));
            double M = 0;
            bool close = false;
            for (size_t k = 0; k < H; k++) {
                in[k] = (int)k == par || glm::length2(T.p(s, k) - T.p(s, par)) < 0.2 * r2;
                if (in[k]) M += T.gm[k];
                if ((int)k != par && T.reach[k] > 0 && glm::length2(T.p(s, k) - x) < T.reach[k] * T.reach[k] && !(in[k] && T.reach[k] * T.reach[k] > r2)) close = true;
            }
            if (close) { // passing another body: step by step
                for (int k = 0; k < n && hit < 0; k++) hit = direct(s + k);
                s += n;
                continue;
            }
            auto centre = [&](const std::vector<dvec3>& p) {
                dvec3 c(0.0);
                for (size_t k = 0; k < H; k++)
                    if (in[k]) c += p[k] * (T.gm[k] / M);
                return c;
            };
            auto where = [&](int st, double u) {
                for (size_t k = 0; k < H; k++) at[k] = u <= 0.0 ? T.p(st, k) : between(st, u, k);
            };
            // What the orbit leaves out: the others, less their pull on the centre, and that those
            // inside are not all in one place.
            auto nudge = [&](const dvec3& rel) {
                dvec3 c = centre(at), p = c + rel, a(0.0);
                double rr = glm::dot(rel, rel);
                a += rel * (M / (rr * std::sqrt(rr)));
                for (size_t k = 0; k < H; k++) {
                    dvec3 d = at[k] - p;
                    double d2 = glm::dot(d, d);
                    a += d * (T.gm[k] / (d2 * std::sqrt(d2)));
                    if ((int)k == par && T.bulge[k] > 0) a += stability::bulge(-d, T.axis[k], T.bulge[k]) * T.gm[k];
                    if (in[k]) continue;
                    dvec3 e = at[k] - c;
                    double e2 = glm::dot(e, e);
                    a -= e * (T.gm[k] / (e2 * std::sqrt(e2)));
                }
                return a;
            };
            dvec3 vc(0.0);
            for (size_t k = 0; k < H; k++)
                if (in[k]) vc += T.v(s, k) * (T.gm[k] / M);
            where(s, 0.0);
            dvec3 rel = x - centre(at), rv = v - vc;
            const int m = every == 1 ? parts : 1;
            const double dt = T.h * n / m;
            for (int st = 0; st < (every == 1 ? n : 1); st++)
                for (int i = 0; i < m; i++) {
                    rv += nudge(rel) * (dt * 0.5);
                    keplerDrift(M, rel, rv, dt);
                    if (i + 1 < m) where(s + st, (i + 1.0) / m);
                    else where(every == 1 ? s + st + 1 : s + n, 0.0);
                    rv += nudge(rel) * (dt * 0.5);
                }
            s += n;
            vc = dvec3(0.0);
            for (size_t k = 0; k < H; k++)
                if (in[k]) vc += T.v(s, k) * (T.gm[k] / M);
            x = centre(at) + rel;
            v = vc + rv;
            for (size_t k = 0; k < H; k++)
                if (in[k] && glm::length2(at[k] - x) < T.radius[k] * T.radius[k]) hit = (int)k;
        }
        b.pos = x;
        b.vel = v;
        if (hit >= 0) {
            b.alive = false;
            changed = true;
            LOGI("impact: %s hit %s", b.name.c_str(), bodies[T.heavy[hit]].name.c_str());
        } else if (b.parent >= 0 && b.level == 2) {
            // A moon that got away goes round the star from now on.
            const Body& P = bodies[b.parent];
            int up = P.parent >= 0 ? P.parent : 0;
            double D = glm::length(P.pos - bodies[up].pos), hill = D * std::cbrt(P.mass / (3.0 * bodies[up].mass));
            if (glm::length(b.pos - P.pos) > 1.2 * hill) {
                LOGI("%s has escaped from %s", b.name.c_str(), P.name.c_str());
                b.parent = P.parent;
                b.level = 1;
            }
        }
    };
    const int n = (int)small.size(), block = 48;
    if (n < 40) for (int i = 0; i < n; i++) one(i);
    else
        JobSystem::get().parallelFor((n + block - 1) / block, [&](int k) {
            for (int i = k * block; i < std::min(k * block + block, n); i++) one(i);
        });
    if (changed) sortOut();
}

int StarSystem::advance(double newTime, int maxSteps) {
    double delta = newTime - time;
    if (delta == 0) {
        lastSteps = 0;
        return 0;
    }
    int steps = (int)std::ceil(std::abs(delta) / dt_);
    double h;
    if (steps > maxSteps) {
        steps = maxSteps;
        h = dt_ * (delta > 0 ? 1 : -1);
    } else {
        h = delta / steps;
    }
    std::vector<int> small;
    for (size_t i = 0; i < bodies.size(); i++)
        if (bodies[i].alive && bodies[i].small) small.push_back((int)i);
    // The heavy ones first; the small ones then follow in the field they left behind. (In
    // stretches, as the list of the heavy changes when two of them collide.)
    for (int done = 0; done < steps;) {
        int before = collisions, n = advanceHeavy(steps - done, h, !small.empty());
        done += n;
        if (!small.empty()) {
            advanceSmall(*track_, small);
            small.erase(std::remove_if(small.begin(), small.end(), [&](int i) { return !bodies[i].alive; }), small.end());
        }
        if (collisions != before) sortOut(), recomputeTimestep();
    }
    lastSteps = steps;
    return steps;
}

// Up to so many steps of the stars, planets and large moons, ending early when two of them
// have met. Returns how many. Leaves their path in track_.
int StarSystem::advanceHeavy(int steps, double h, bool keepTrack) {
    static const double w1 = 1.0 / (2.0 - std::cbrt(2.0));
    static const double w0 = -std::cbrt(2.0) * w1;
    const double c[4] = {w1 * 0.5, (w0 + w1) * 0.5, (w0 + w1) * 0.5, w1 * 0.5};
    const double d[3] = {w1, w0, w1};
    std::vector<int> heavy;
    for (size_t i = 0; i < bodies.size(); i++)
        if (bodies[i].alive && !bodies[i].small) heavy.push_back((int)i);
    const size_t n = heavy.size();
    if (!track_) track_ = std::make_shared<Track>();
    Track& T = *track_;
    auto note = [&]() {
        for (int i : heavy) T.pos.push_back(bodies[i].pos), T.vel.push_back(bodies[i].vel);
    };
    if (keepTrack) {
        T.heavy = heavy;
        T.h = h;
        T.pos.clear(), T.vel.clear(), T.gm.clear(), T.radius.clear(), T.reach.clear(), T.bulge.clear(), T.axis.clear();
        for (int i : heavy) {
            const Body& b = bodies[i];
            T.gm.push_back(b.gm());
            T.radius.push_back(b.radius);
            T.bulge.push_back(b.j2 * b.radius * b.radius);
            T.axis.push_back(b.spinAxis);
            double reach = 0;
            if (b.type != BodyType::Star) {
                int p = b.parent >= 0 ? b.parent : 0;
                reach = 4.0 * glm::length(b.pos - bodies[p].pos) * std::cbrt(b.mass / (3.0 * bodies[p].mass));
            }
            T.reach.push_back(reach);
        }
        note();
    }
    std::vector<dvec3> x(n), v(n), acc(n);
    // Moons feel that their planet is not a ball.
    struct Pull { size_t moon, planet; double q; dvec3 axis; };
    std::vector<Pull> bulges;
    for (size_t i = 0; i < n; i++) {
        const Body& m = bodies[heavy[i]];
        if (m.level != 2 || m.parent < 0 || bodies[m.parent].j2 <= 0) continue;
        for (size_t j = 0; j < n; j++)
            if (heavy[j] == m.parent) bulges.push_back({i, j, bodies[m.parent].j2 * bodies[m.parent].radius * bodies[m.parent].radius, bodies[m.parent].spinAxis});
    }
    std::vector<double> gm(n);
    for (size_t i = 0; i < n; i++) x[i] = bodies[heavy[i]].pos, v[i] = bodies[heavy[i]].vel, gm[i] = bodies[heavy[i]].gm();
    int s = 0;
    for (; s < steps;) {
        for (int k = 0; k < 4; k++) {
            for (size_t i = 0; i < n; i++) x[i] += v[i] * (c[k] * h);
            if (k == 3) break;
            std::fill(acc.begin(), acc.end(), dvec3(0.0));
            for (size_t i = 0; i < n; i++)
                for (size_t j = i + 1; j < n; j++) {
                    dvec3 e = x[j] - x[i];
                    double r2 = glm::dot(e, e) + 1.0, inv = 1.0 / (r2 * std::sqrt(r2));
                    acc[i] += e * (gm[j] * inv);
                    acc[j] -= e * (gm[i] * inv);
                }
            for (const Pull& b : bulges) {
                const dvec3 f = stability::bulge(x[b.moon] - x[b.planet], b.axis, b.q);
                acc[b.moon] += f * gm[b.planet];
                acc[b.planet] -= f * gm[b.moon];
            }
            for (size_t i = 0; i < n; i++) v[i] += acc[i] * (d[k] * h);
        }
        time += h;
        s++;
        for (size_t i = 0; i < n; i++) bodies[heavy[i]].pos = x[i], bodies[heavy[i]].vel = v[i];
        if (keepTrack) note();
        if ((s & 3) == 0 || s == steps) {
            int before = collisions;
            handleCollisions();
            if (collisions != before) break;
        }
    }
    T.steps = s;
    return s;
}
