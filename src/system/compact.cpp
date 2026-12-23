#include "system/compact.h"
#include "universe/stars.h"
#include "core/rng.h"
#include <algorithm>

namespace compact {

double isco(double a) {
    double z1 = 1.0 + std::cbrt(1.0 - a * a) * (std::cbrt(1.0 + a) + std::cbrt(1.0 - a));
    double z2 = std::sqrt(3.0 * a * a + z1 * z1);
    return 3.0 + z2 - std::sqrt((3.0 - z1) * (3.0 + z1 + 2.0 * z2));
}

double efficiency(double a) {
    double r = isco(a), s = std::pow(r, -1.5);
    double e = (1.0 - 2.0 / r + a * s) / std::sqrt(1.0 - 3.0 / r + 2.0 * a * s);
    return 1.0 - e;
}

double eddingtonRate(double massKg, double a) {
    double L = 1.26e31 * massKg / units::M_SUN; // W
    return L / (efficiency(a) * units::C * units::C);
}

double diskTemperature(double r, double a, double massKg, double mdot) {
    double r0 = isco(a);
    if (r <= r0 * 1.0001) return 0.0;
    // Page & Thorne (1974), equation 15n, with x = sqrt(r).
    double x = std::sqrt(r), x0 = std::sqrt(r0), ac = std::acos(std::clamp(a, -1.0, 1.0));
    double x1 = 2.0 * std::cos((ac - units::PI) / 3.0), x2 = 2.0 * std::cos((ac + units::PI) / 3.0), x3 = -2.0 * std::cos(ac / 3.0);
    auto term = [&](double p, double q, double s) {
        if (std::abs(p) < 1e-9) return 0.0;
        return 3.0 * (p - a) * (p - a) / (p * (p - q) * (p - s)) * std::log((x - p) / (x0 - p));
    };
    double b = x - x0 - 1.5 * a * std::log(x / x0) - term(x1, x2, x3) - term(x2, x1, x3) - term(x3, x1, x2);
    double f = 1.5 / (x * x * (x * x * x - 3.0 * x + 2.0 * a)) * std::max(b, 0.0);
    double rg = gravRadius(massKg);
    double F = mdot * units::C * units::C / (rg * rg) / (4.0 * units::PI * x * x) * f; // W/m^2 from each face
    return std::pow(F / units::SIGMA_SB, 0.25);
}

double visibleRadiance(double T) {
    if (T < 300.0) return 0.0;
    return (std::exp(25923.0 / 5772.0) - 1.0) / (std::exp(std::min(25923.0 / T, 600.0)) - 1.0);
}

double diskVisibleLuminosity(double a, double massKg, double mdot, double rIn, double rOut) {
    double rg = gravRadius(massKg), sum = 0;
    const int N = 200;
    double step = std::log(rOut / rIn) / N;
    for (int i = 0; i < N; i++) {
        double r = rIn * std::exp((i + 0.5) * step);
        double T = diskTemperature(r, a, massKg, mdot);
        sum += visibleRadiance(T) * 4.0 * units::PI * r * r * step;
    }
    return sum * rg * rg * units::SIGMA_SB * std::pow(units::T_SUN, 4.0);
}

// Radius of the Roche lobe over the separation (Eggleton 1983); q: mass over the other's.
static double roche(double q) {
    double c = std::cbrt(q), c2 = c * c;
    return 0.49 * c2 / (0.6 * c2 + std::log(1.0 + c));
}

Spec spec(uint64_t id, bool bh, double massSun) {
    Spec s;
    Rng r(hashCombine(id, 0xB1ACC0ull));
    double mass = massSun * units::M_SUN, M = gravRadius(mass);
    bool super = bh && massSun > SUPERMASSIVE;
    if (bh) {
        s.spin = super ? r.range(0.3, 0.98) : std::min(0.05 + 0.95 * std::sqrt(r.uniform()), 0.98);
        s.radius = 2.0 * M;
    } else {
        s.radius = r.range(11.4e3, 12.8e3);
        s.period = r.chance(0.2) ? r.logUniform(0.0016, 0.02) : r.logUniform(0.03, 3.0); // recycled or young
        s.magTilt = r.range(0.2, 1.1);
        s.temperature = r.logUniform(3e5, 1.5e6);
        s.jet = s.period < 1.5 ? r.logUniform(1.5, 8.0) : 0.0;
        s.spin = std::min(0.2, 0.0004 / s.period); // I w c / (G M^2), I ~ 1.4e38 kg m^2
        double sun = 4.0 * units::PI * s.radius * s.radius * units::SIGMA_SB * std::pow(units::T_SUN, 4.0);
        s.luminosity = sun * visibleRadiance(s.temperature);
    }
    bool fed = super || r.chance(bh ? 0.6 : 0.3);
    if (!fed) return s;
    double rIn = bh ? isco(s.spin) * M * 1.0005 : std::max(isco(s.spin) * M, s.radius * 1.15);
    if (super) {
        s.eddington = r.logUniform(1e-4, 0.5);
        s.diskOuter = r.range(400.0, 1500.0) * M;
    } else {
        // A companion filling its Roche lobe spills gas into a disk.
        bool massive = bh && r.chance(0.45);
        s.donorMass = massive ? r.range(4.0, std::min(18.0, massSun * 1.5 + 3.0)) : r.range(0.25, 1.0);
        float L, R, T;
        mainSequence(s.donorMass, L, R, T);
        s.donorRadius = R * units::R_SUN;
        double q = s.donorMass / massSun;
        s.separation = s.donorRadius * 1.01 / roche(q);
        s.diskOuter = 0.65 * roche(1.0 / q) * s.separation;
        s.eddington = r.logUniform(3e-3, 0.6);
    }
    s.diskInner = rIn;
    s.mdot = s.eddington * eddingtonRate(mass, bh ? s.spin : 0.0);
    if (bh) s.jet = s.spin > 0.4 && r.chance(0.6) ? r.logUniform(2.0, 20.0) : 0.0;
    double dl = diskVisibleLuminosity(s.spin, mass, s.mdot, rIn / M, s.diskOuter / M);
    // Colour of its light: the temperature weighted by what shows.
    if (bh) {
        double num = 0, den = 0;
        for (int i = 0; i < 60; i++) {
            double rr = rIn / M * std::pow(s.diskOuter / rIn, (i + 0.5) / 60.0), T = diskTemperature(rr, s.spin, mass, s.mdot);
            double w = visibleRadiance(T) * rr * rr;
            num += w * std::min(T, 40000.0);
            den += w;
        }
        s.temperature = den > 0 ? num / den : 6000.0;
    }
    s.luminosity += dl;
    return s;
}

} // namespace compact
