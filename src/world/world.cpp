#include "world/world.h"
#include "system/system.h"
#include "core/rng.h"
#include "core/log.h"

World::World(uint64_t s) : seed(s), universe(s) { findHome(); }

World::~World() = default;

void World::findHome() {
    // Search the home galaxy's disk for a Sun-like star that has a temperate,
    // Earth-like planet. Deterministic for a given seed.
    const Galaxy& g = universe.home();
    Rng r(hashCombine(seed, 0x40E));
    for (int attempt = 0; attempt < 200; attempt++) {
        double rad = g.radius * r.range(0.35, 0.65);
        double ang = r.uniform() * units::TAU;
        dvec3 p(rad * std::cos(ang), rad * std::sin(ang), r.normal() * g.radius * g.diskHeight * 0.5);
        int cls = r.chance(0.5) ? 2 : 1;
        ivec3 key = ivec3(glm::floor(p / kStarClasses[cls].sectorLy));
        auto stars = generateSector(g, cls, key);
        for (auto& s : stars) {
            if (s.kind != StarKind::MainSequence || s.mass < 0.6f || s.mass > 1.3f) continue;
            auto sys = StarSystem::generate(s, g.fromLocalLy(s.posLy), 0.0, false);
            bool hasStar2 = false;
            for (auto& b : sys->bodies)
                if (b.type == BodyType::Star && &b != &sys->bodies[0]) hasStar2 = true;
            for (auto& b : sys->bodies) {
                if (b.type == BodyType::Terrestrial && b.level == 1 && b.surf.life && !hasStar2 &&
                    b.surf.waterFraction > 0.45f && b.surf.waterFraction < 0.8f &&
                    b.surf.vegColor.g > b.surf.vegColor.r && b.temperature > 270 && b.temperature < 300) {
                    homeStar_ = s;
                    homeStarValid_ = true;
                    LOGI("home star: %s (%s) after %d attempts", s.name().c_str(), s.spectralClass().c_str(), attempt + 1);
                    return;
                }
            }
        }
    }
    LOGW("no Earth-like home system found; using an arbitrary star");
    auto stars = generateSector(g, 2, ivec3(glm::floor(dvec3(g.radius * 0.5, 0, 0) / kStarClasses[2].sectorLy)));
    if (!stars.empty()) {
        homeStar_ = stars[0];
        homeStarValid_ = true;
    }
}

BigPos World::homePosition() {
    if (!homeStarValid_) return universe.home().pos;
    return universe.home().fromLocalLy(homeStar_.posLy);
}

void World::activateSystem(const StarDesc& s) {
    if (system && system->star.id == s.id) return;
    const Galaxy* g = universe.findById(s.galaxyId);
    if (!g) return;
    system = StarSystem::generate(s, g->fromLocalLy(s.posLy), simTime);
    LOGI("activated system %s with %zu bodies (dt=%.0fs)", s.name().c_str(), system->bodies.size(), system->minPeriod() / 120.0);
}

void World::update(const BigPos& cam, double dt) {
    universe.updateNearby(cam, 40e6);
    const Galaxy* g = universe.containing(cam);
    if (g) {
        if (!host || host->id != g->id) host = *g;
    } else host.reset();
    stars.setGalaxy(host ? &*host : nullptr);
    if (host) stars.update(host->toLocalLy(cam));

    // Activate the system of the nearest star when close enough; drop it when far.
    if (system && glm::length(cam - system->origin) / units::LY > 0.6) system.reset();
    if (host) {
        dvec3 camLy = host->toLocalLy(cam);
        if (!system) {
            const StarDesc* s = stars.nearest(camLy, 0.3);
            if (s) activateSystem(*s);
        }
    }

    if (!paused) {
        simTime += dt * timeWarp;
    }
    if (system) {
        system->advance(simTime);
        // If the integrator could not keep up, let the clock follow the simulation.
        if (std::abs(system->time - simTime) > 1e-6) simTime = system->time;
    }
}
