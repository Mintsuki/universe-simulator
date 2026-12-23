// Individual stars inside a galaxy, generated per sector on demand. Stars are
// split into luminosity classes; brighter classes are rarer and are stored in
// larger sectors that are loaded out to larger distances, so the visible sky
// is complete down to a roughly constant apparent brightness.
#pragma once

#include "universe/galaxy.h"
#include <vector>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <atomic>
#include <string>

enum class StarKind : uint8_t { MainSequence, WhiteDwarf, Giant, BrightGiant, Supergiant, NeutronStar, BlackHole };

struct StarDesc {
    uint64_t id = 0;
    uint64_t galaxyId = 0;
    dvec3 posLy{0};      // galaxy-local, light years
    float mass = 1;      // solar masses
    float radius = 1;    // solar radii
    float lum = 1;       // solar luminosities
    float temp = 5772;   // kelvin
    StarKind kind = StarKind::MainSequence;
    uint8_t cls = 0;     // luminosity class / sector layer
    float metal = 0;     // [Fe/H]-like, affects planet formation

    std::string name() const;
    std::string spectralClass() const;
    double absMag() const;
};

const char* starKindName(StarKind k);
vec3 blackbodyColor(double tempK);  // linear RGB, normalised to max component 1
// Main sequence properties for a mass (used by the system generator for companions).
void mainSequence(double mass, float& lum, float& radius, float& temp);

constexpr int STAR_CLASSES = 6;
struct StarClassInfo {
    double sectorLy;
    int loadRadius;
    double frac;
};
extern const StarClassInfo kStarClasses[STAR_CLASSES];

std::vector<StarDesc> generateSector(const Galaxy& g, int cls, const ivec3& key);
StarDesc galacticCentre(const Galaxy& g); // its supermassive black hole

struct StarSector {
    int cls;
    ivec3 key;
    std::vector<StarDesc> stars;
};

class StarField {
public:
    StarField();
    ~StarField();
    void setGalaxy(const Galaxy* g); // nullptr = intergalactic space
    const Galaxy* galaxy() const { return hasGalaxy_ ? &galaxy_ : nullptr; }
    // Stream sectors around the camera (galaxy-local light years).
    void update(const dvec3& camLy);
    // True once if the set of loaded stars changed since the last call.
    bool takeChanged() { bool c = changed_; changed_ = false; return c; }
    const std::vector<std::shared_ptr<StarSector>>& sectors() const { return loadedList_; }
    size_t starCount() const { return starCount_; }
    size_t pendingJobs() const { return sh_->pending.load(); }
    // Nearest loaded star to a galaxy-local position.
    const StarDesc* nearest(const dvec3& posLy, double maxLy, double minLum = 0.0) const;
    const StarDesc* findById(uint64_t id) const;

private:
    struct Key {
        int cls, x, y, z;
        bool operator==(const Key& o) const { return cls == o.cls && x == o.x && y == o.y && z == o.z; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const {
            return (size_t)((uint64_t)k.cls * 1000003ull ^ (uint64_t)(uint32_t)k.x * 73856093ull ^
                            (uint64_t)(uint32_t)k.y * 19349663ull ^ (uint64_t)(uint32_t)k.z * 83492791ull);
        }
    };
    Galaxy galaxy_;
    bool hasGalaxy_ = false;
    uint64_t generation_ = 0;
    std::unordered_map<Key, std::shared_ptr<StarSector>, KeyHash> loaded_;
    std::unordered_map<Key, bool, KeyHash> requested_;
    std::vector<std::shared_ptr<StarSector>> loadedList_;
    struct Shared {
        std::mutex m;
        std::vector<std::pair<uint64_t, std::shared_ptr<StarSector>>> done;
        std::atomic<size_t> pending{0};
    };
    std::shared_ptr<Shared> sh_;
    bool changed_ = false;
    size_t starCount_ = 0;
    double radiusScale_ = 1.0;
};
