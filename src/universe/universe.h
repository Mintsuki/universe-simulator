// The universe: an unbounded lattice of cells, each holding a deterministic
// set of galaxies whose count follows a large-scale clustering field.
#pragma once

#include "universe/galaxy.h"
#include <vector>
#include <unordered_map>
#include <memory>

class Universe {
public:
    static constexpr double CELL_LY = 4.0e6;

    explicit Universe(uint64_t seed);
    uint64_t seed() const { return seed_; }

    const std::vector<Galaxy>& cell(const ivec3& c);
    const Galaxy& home() { return cell(ivec3(0))[0]; }

    // Rebuild the list of galaxies around a position (call when it moves).
    void updateNearby(const BigPos& p, double radiusLy);
    const std::vector<const Galaxy*>& nearby() const { return nearby_; }
    // Galaxy the point is inside (within 1.6 radii), if any; the closest such one.
    const Galaxy* containing(const BigPos& p);
    const Galaxy* findById(uint64_t id);

private:
    uint64_t seed_;
    struct Key {
        int x, y, z;
        bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const {
            return (size_t)(((uint64_t)(uint32_t)k.x * 73856093ull) ^ ((uint64_t)(uint32_t)k.y * 19349663ull) ^
                            ((uint64_t)(uint32_t)k.z * 83492791ull));
        }
    };
    std::unordered_map<Key, std::unique_ptr<std::vector<Galaxy>>, KeyHash> cells_;
    std::vector<const Galaxy*> nearby_;
    ivec3 nearbyCenter_{INT32_MIN};
    double nearbyRadius_ = 0;
};
