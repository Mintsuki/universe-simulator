// Simulation state: the procedural universe, streamed stars, the active star
// system with its N-body simulation, and simulation time.
#pragma once

#include "universe/universe.h"
#include "universe/stars.h"
#include <memory>
#include <optional>

class StarSystem;

class World {
public:
    explicit World(uint64_t seed);
    ~World();

    uint64_t seed;
    Universe universe;
    StarField stars;
    std::optional<Galaxy> host;  // galaxy the camera is in

    double simTime = 0.0;        // seconds
    double timeWarp = 1.0;
    bool paused = false;

    std::unique_ptr<StarSystem> system;  // active system (nearest star)

    void update(const BigPos& cam, double dt);
    BigPos homePosition();
    const StarDesc* homeStar() const { return homeStarValid_ ? &homeStar_ : nullptr; }
    // Activate the system of a given star (used by travel/go-to).
    void activateSystem(const StarDesc& s);

private:
    StarDesc homeStar_;
    bool homeStarValid_ = false;
    void findHome();
    double lastSystemCheck_ = -1e9;
};
