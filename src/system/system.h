// A star system: generated from a star's seed, then evolved with a direct
// N-body integrator (no fixed rails). Bodies can collide and merge, and users
// can perturb them.
#pragma once

#include "system/body.h"
#include <vector>

class StarSystem {
public:
    StarDesc star;
    BigPos origin;               // world position of the system origin (primary star at t=0)
    std::vector<Body> bodies;
    double time = 0;             // simulation time the state corresponds to

    static std::unique_ptr<StarSystem> generate(const StarDesc& s, const BigPos& origin, double time);

    BigPos bodyPos(int i) const { return origin + bodies[i].pos; }
    int findById(uint64_t id) const;
    // Primary (most massive) star index.
    int primary() const { return 0; }
    // Body whose gravity dominates at a world point (for reference frames/orbits).
    int dominantBody(const dvec3& posRel) const;
    // Total stellar irradiance (W/m^2) and dominant light direction at a point.
    double irradiance(const dvec3& posRel, dvec3* dirToLight = nullptr) const;

    // Advance the simulation to newTime with a symplectic 4th-order integrator.
    // Returns the number of substeps taken (capped; time may lag if capped).
    int advance(double newTime, int maxSteps = 4000);
    double minPeriod() const { return minPeriod_; }
    void recomputeTimestep();
    int lastSteps = 0;
    int collisions = 0;

    // Osculating orbit of body i relative to its parent: returns false if unbound.
    bool osculating(int i, double& a, double& e, dvec3& periapsisDir, dvec3& normal) const;

    // Sandbox: add a body with a given state.
    int addBody(const Body& b);

private:
    double minPeriod_ = 1e9;
    double dt_ = 1000;
    void accelerations(std::vector<dvec3>& acc) const;
    void handleCollisions();
};
