// The small bodies of a star system: irregular moons, asteroids and comets. They feel
// the gravity of the stars, planets and large moons like everything else, but pull on
// nothing themselves (test particles), so there can be a hundred or more of them.
#pragma once

#include "system/system.h"

// Moves a state on along its two-body orbit (any conic), by dt seconds of either sign.
void keplerDrift(double mu, dvec3& r, dvec3& v, double dt);

struct SmallSetup {
    double frost;          // frost line (AU)
    double lum;            // of the stars the planets go round (L_sun)
    double starMass;       // the same (kg)
    bool circumbinary;
    dquat rot;             // the plane of the system
    double outer;          // how far out planets could be (AU)
    double limit;          // beyond it a second star takes everything away (AU)
    double t;              // the time to place them for
};
// Adds them behind the bodies that are there already.
void addSmallBodies(StarSystem& sys, const SmallSetup& s);

// How briskly the ice of a comet turns to gas under so much sunlight (W/m2): 1 at the
// Earth's distance from the Sun, next to nothing beyond three times that.
double cometActivity(double irradiance);
