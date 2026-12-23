// A star system: generated from a star's seed, then evolved with a direct
// N-body integrator (no fixed rails). Bodies can collide and merge, and users
// can perturb them.
#pragma once

#include "system/body.h"
#include <memory>
#include <string>
#include <vector>

// A swarm of bodies too small and too many to follow one by one.
struct Belt {
    std::string name;
    double aIn = 0, aOut = 0;   // semi-major axes (m)
    double ecc = 0, inc = 0;    // typical eccentricity and tilt (rad)
    double aGiant = 0;          // the giant that keeps gaps in it (m, 0: none)
    int camp = 0;               // Trojans: 1 ahead of the giant, -1 behind it
    double lonAtT = 0, t = 0;   // the middle of the camp (rad) at a time
    int count = 0;
    vec3 color{0.7f};
    uint32_t seed = 0;
    dquat frame;                // plane of the system
    int parent = 0;
    double mu = 0;
};
// One of its members, for drawing: elements of its orbit, and where it is on it at time t.
struct BeltDot {
    double a, e, inc, lan, peri, M, n, bright;
    dvec3 at(double since) const; // in the plane of the system, round the star (m)
};
std::vector<BeltDot> beltDots(const Belt& b, double t);
// Orbits a giant keeps clear, by their semi-major axis.
bool inBeltGap(double a, double aGiant);

class StarSystem {
public:
    StarDesc star;
    BigPos origin;               // world position of the system origin (primary star at t=0)
    std::vector<Body> bodies;    // the small ones (Body::small) last
    std::vector<Belt> belts;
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
    struct Track;
    std::shared_ptr<Track> track_;
    int advanceHeavy(int steps, double h, bool keepTrack);
    void advanceSmall(const Track& T, const std::vector<int>& small);
    void handleCollisions();
};
