// Physics of black holes and neutron stars: radii of the Kerr geometry, and the
// thin accretion disk around them (Novikov & Thorne 1973, Page & Thorne 1974).
// Lengths in units of the gravitational radius GM/c^2, spin a = J/M in [0, 1).
#pragma once

#include "core/math.h"

namespace compact {

inline double gravRadius(double massKg) { return units::G * massKg / (units::C * units::C); }
inline double gravTime(double massKg) { return gravRadius(massKg) / units::C; }
inline double horizon(double a) { return 1.0 + std::sqrt(1.0 - a * a); }
// Innermost stable circular orbit, with the spin.
double isco(double a);
// Fraction of rest energy released by gas on its way to the innermost orbit.
double efficiency(double a);
// Effective temperature (K) of the disk at radius r, for an accretion rate in kg/s.
double diskTemperature(double r, double a, double massKg, double mdot);
// Visible-band radiance of a black body relative to the Sun's surface.
double visibleRadiance(double T);
// Accretion rate (kg/s) at the Eddington limit.
double eddingtonRate(double massKg, double a);
// Visible light of the whole disk (W, on the scale of a Sun-like spectrum).
double diskVisibleLuminosity(double a, double massKg, double mdot, double rIn, double rOut);

// What surrounds a black hole or neutron star, drawn from its id alone (so the
// star map and the system agree).
struct Spec {
    double spin = 0;          // J c / (G M^2)
    double donorMass = 0;     // companion losing gas to it (solar masses), 0: none
    double donorRadius = 0;   // m
    double separation = 0;    // m, circular orbit
    double diskInner = 0, diskOuter = 0; // m, 0: no disk
    double mdot = 0;          // kg/s
    double eddington = 0;     // the same as a fraction of the limit
    double jet = 0;           // brightness of jets or beams
    double magTilt = 0;       // neutron stars: magnetic axis from the spin axis (rad)
    double period = 0;        // neutron stars: spin period (s)
    double radius = 0;        // m: horizon scale 2 GM/c^2, or the neutron star's surface
    double temperature = 0;   // surface, or colour of the disk's visible light (K)
    double luminosity = 0;    // visible light (W, on the scale of a Sun-like spectrum)
};
constexpr double SUPERMASSIVE = 1000.0; // solar masses
Spec spec(uint64_t id, bool blackHole, double massSun);

} // namespace compact
