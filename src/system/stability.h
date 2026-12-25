// Where an orbit lasts. Rules found by following very many orbits for a very long time, and the
// arithmetic of orbits in step with each other.
#pragma once

#include "core/math.h"
#include <algorithm>
#include <cmath>

namespace stability {

// Planets of one star of a pair, and planets that circle both: how far out, or how close in, they may be, in
// parts of the distance of the two (Holman & Wiegert 1999). mu: the other star's (the lesser one's) part of the mass; e: of
// their orbit.
inline double besideStar(double mu, double e) { return 0.464 - 0.38 * mu - 0.631 * e + 0.586 * mu * e + 0.15 * e * e - 0.198 * mu * e * e; }
inline double roundBoth(double mu, double e) { return 1.6 + 5.1 * e - 2.22 * e * e + 4.12 * mu - 4.27 * e * mu - 5.09 * mu * mu + 4.61 * e * e * mu * mu; }

// How far a planet of mass m (star: M) keeps its moons, on an orbit of semi-major axis a.
inline double hill(double a, double m, double M) { return a * std::cbrt(m / (3.0 * M)); }
// Moons, in parts of that: those that go round with their planet, and those that go the other way and
// hold on much farther out (Domingos, Winter & Yokoyama 2006). eP, eM: of the planet's orbit and the moon's.
inline double moon(double eP, double eM, bool backwards) {
    return std::max(backwards ? 0.9309 * (1.0 - 1.0764 * eP - 0.9812 * eM) : 0.4895 * (1.0 - 1.0305 * eP - 0.2738 * eM), 0.0);
}

// The pull of the bulge on a moon at r from the planet's centre, beyond that of a ball (per GM of the planet).
// q: J2 times the square of the radius.
inline dvec3 bulge(const dvec3& r, const dvec3& axis, double q) {
    const double d2 = glm::dot(r, r), d = std::sqrt(d2), z = glm::dot(r, axis) / d;
    return (r / d * (1.0 - 5.0 * z * z) + axis * (2.0 * z)) * (-1.5 * q / (d2 * d2));
}
// Nearer than this the bulge holds the orbits of moons in the plane of the equator; farther out the star holds them in
// the plane of the planet's own orbit (Laplace). Moons elsewhere, tilted by more than some 39 degrees, would be drawn into longer
// and longer ellipses until they fall (Kozai).
inline double laplace(double q, double a, double e, double m, double M) { return std::pow(2.0 * q * a * a * a * std::pow(1.0 - e * e, 1.5) * m / M, 0.2); }

// How many of their common Hill radii two neighbours keep apart where they come closest.
inline double apart(double a1, double e1, double m1, double a2, double e2, double m2, double M) {
    return (a2 * (1.0 - e2) - a1 * (1.0 + e1)) / (0.5 * (a1 + a2) * std::cbrt((m1 + m2) / (3.0 * M)));
}
// (Two would do with 3.5; several of them side by side for billions of years need some ten of small mass, and
// giants, whose radii are so much larger, eight.)
inline double enough(bool giants) { return giants ? 8.0 : 11.0; }

// Bodies in step: while the inner one goes round p + 1 times, the outer does p times. They meet over and over at
// the same place, which is safe if there the inner one is nearest to what they circle and the outer one farthest from it.
struct Step {
    double n = 0;        // mean motion (rad/s)
    double lambda = 0;   // mean longitude at time 0
    double peri = 0;     // longitude of the pericentre
};
inline Step inStep(const Step& inner, int p) {
    Step o;
    o.n = inner.n * p / (p + 1.0);
    o.lambda = (p * inner.lambda + inner.peri) / (p + 1.0);
    o.peri = inner.peri + units::PI;
    return o;
}
inline double axisFor(double mu, double n) { return std::cbrt(mu / (n * n)); }

}
