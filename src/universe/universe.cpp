#include "universe/universe.h"
#include "core/rng.h"
#include "core/noise.h"

Universe::Universe(uint64_t seed) : seed_(seed) {}

const std::vector<Galaxy>& Universe::cell(const ivec3& c) {
    Key k{c.x, c.y, c.z};
    auto it = cells_.find(k);
    if (it != cells_.end()) return *it->second;

    auto list = std::make_unique<std::vector<Galaxy>>();
    uint64_t cs = hashCombine(seed_, (uint64_t)(uint32_t)c.x, (uint64_t)(uint32_t)c.y, (uint64_t)(uint32_t)c.z);
    Rng r(cs);
    // Large-scale structure: clusters and filaments from a ridged field, voids elsewhere.
    dvec3 pc = dvec3(c) * 0.22;
    double fil = cnoise::ridged(pc, 3, (uint32_t)seed_);
    double blob = cnoise::fbm(pc * 0.5, 2, (uint32_t)seed_ + 17);
    double lambda = 0.15 + 4.5 * std::pow(fil, 3.0) * (1.0 + blob);
    int n = r.poisson(std::max(0.0, lambda));
    bool origin = c == ivec3(0);
    if (origin) n = std::max(n, 3);
    dvec3 base = dvec3(c) * CELL_LY;
    std::vector<dvec3> placed;
    for (int i = 0; i < n; i++) {
        dvec3 off;
        bool big = origin && i == 0;
        if (big) off = dvec3(CELL_LY * 0.5);
        else {
            // Galaxies in a cell tend to group around a local centre.
            dvec3 grp(r.range(0.2, 0.8), r.range(0.2, 0.8), r.range(0.2, 0.8));
            off = (grp + dvec3(r.normal(), r.normal(), r.normal()) * 0.12) * CELL_LY;
            off = glm::clamp(off, dvec3(0.0), dvec3(CELL_LY));
        }
        bool ok = true;
        for (auto& p : placed)
            if (glm::distance(p, off) < 250000.0) ok = false;
        if (!ok) continue;
        placed.push_back(off);
        list->push_back(generateGalaxy(hashCombine(cs, (uint64_t)i), base + off, big));
    }
    auto& ref = *list;
    cells_[k] = std::move(list);
    return ref;
}

void Universe::updateNearby(const BigPos& p, double radiusLy) {
    dvec3 ly = p.approx() / units::LY;
    ivec3 cc = ivec3(glm::floor(ly / CELL_LY));
    if (cc == nearbyCenter_ && radiusLy == nearbyRadius_) return;
    nearbyCenter_ = cc;
    nearbyRadius_ = radiusLy;
    nearby_.clear();
    int R = (int)std::ceil(radiusLy / CELL_LY);
    for (int z = -R; z <= R; z++)
        for (int y = -R; y <= R; y++)
            for (int x = -R; x <= R; x++) {
                if (x * x + y * y + z * z > (R + 1) * (R + 1)) continue;
                const auto& cl = cell(cc + ivec3(x, y, z));
                for (auto& g : cl) nearby_.push_back(&g);
            }
    // Keep the cache bounded: drop far cells (pointers in nearby_ remain valid
    // because we only drop cells outside the current neighbourhood).
    if (cells_.size() > 40000) {
        for (auto it = cells_.begin(); it != cells_.end();) {
            ivec3 d = ivec3(it->first.x, it->first.y, it->first.z) - cc;
            if (std::abs(d.x) > R + 2 || std::abs(d.y) > R + 2 || std::abs(d.z) > R + 2) it = cells_.erase(it);
            else ++it;
        }
    }
}

const Galaxy* Universe::containing(const BigPos& p) {
    dvec3 ly = p.approx() / units::LY;
    ivec3 cc = ivec3(glm::floor(ly / CELL_LY));
    const Galaxy* best = nullptr;
    double bestD = 1e300;
    for (int z = -1; z <= 1; z++)
        for (int y = -1; y <= 1; y++)
            for (int x = -1; x <= 1; x++)
                for (auto& g : cell(cc + ivec3(x, y, z))) {
                    double d = glm::length(p - g.pos) / units::LY;
                    if (d < g.radius * 1.6 && d / g.radius < bestD) {
                        bestD = d / g.radius;
                        best = &g;
                    }
                }
    return best;
}

const Galaxy* Universe::findById(uint64_t id) {
    for (auto& [k, v] : cells_)
        for (auto& g : *v)
            if (g.id == id) return &g;
    return nullptr;
}
