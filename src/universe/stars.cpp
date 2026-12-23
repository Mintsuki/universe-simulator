#include "universe/stars.h"
#include "universe/names.h"
#include "core/rng.h"
#include "core/jobs.h"
#include "system/compact.h"
#include <algorithm>
#include <cstdio>

const StarClassInfo kStarClasses[STAR_CLASSES] = {
    {20.0, 3, 0.80},     // M dwarfs, white dwarfs
    {40.0, 3, 0.12},     // K dwarfs
    {60.0, 4, 0.07},     // G and F dwarfs
    {110.0, 4, 0.010},   // A dwarfs, red giants
    {300.0, 4, 0.0015},  // B dwarfs, bright giants
    {1200.0, 4, 0.00002} // O dwarfs, supergiants, remnants
};

const char* starKindName(StarKind k) {
    switch (k) {
    case StarKind::MainSequence: return "Main sequence star";
    case StarKind::WhiteDwarf: return "White dwarf";
    case StarKind::Giant: return "Giant star";
    case StarKind::BrightGiant: return "Bright giant";
    case StarKind::Supergiant: return "Supergiant";
    case StarKind::NeutronStar: return "Neutron star";
    case StarKind::BlackHole: return "Black hole";
    }
    return "Star";
}

std::string StarDesc::spectralClass() const {
    if (kind == StarKind::WhiteDwarf) return temp > 12000 ? "DA" : "DC";
    if (kind == StarKind::NeutronStar) return "NS";
    if (kind == StarKind::BlackHole) return "BH";
    const char* letters = "OBAFGKM";
    double bounds[] = {30000, 10000, 7500, 6000, 5200, 3700, 2300};
    int i = 0;
    while (i < 6 && temp < bounds[i]) i++;
    double hi = i == 0 ? 50000 : bounds[i - 1], lo = bounds[i];
    int sub = (int)std::clamp((hi - temp) / (hi - lo) * 10.0, 0.0, 9.0);
    const char* lc = kind == StarKind::Supergiant ? "I" : kind == StarKind::BrightGiant ? "II" : kind == StarKind::Giant ? "III" : "V";
    char buf[16];
    snprintf(buf, sizeof buf, "%c%d %s", letters[i], sub, lc);
    return buf;
}

double StarDesc::absMag() const { return 4.83 - 2.5 * std::log10(std::max(lum, 1e-12f)); }

std::string StarDesc::name() const {
    // Bright stars get a proper name, the rest a catalogue designation.
    if (lum > 2.0f || (id % 7) == 0) return makeName(id, 2, 3);
    return catalogName(cls >= 3 ? "HSC" : "GSC", id);
}

static vec3 blackbodyRaw(double t) {
    // Fit of the Planckian locus in linear sRGB (after Tanner Helland, linearised).
    t = clampd(t, 1000.0, 40000.0) / 100.0;
    double r, g, b;
    if (t <= 66) r = 255;
    else r = 329.698727446 * std::pow(t - 60, -0.1332047592);
    if (t <= 66) g = 99.4708025861 * std::log(t) - 161.1195681661;
    else g = 288.1221695283 * std::pow(t - 60, -0.0755148492);
    if (t >= 66) b = 255;
    else if (t <= 19) b = 0;
    else b = 138.5177312231 * std::log(t - 10) - 305.0447927307;
    vec3 c((float)clampd(r, 0, 255) / 255.f, (float)clampd(g, 0, 255) / 255.f, (float)clampd(b, 0, 255) / 255.f);
    return glm::pow(c, vec3(2.2f));
}

vec3 blackbodyColor(double t) {
    // White balanced so a Sun-like star is white, as an adapted eye sees it.
    static const vec3 ref = blackbodyRaw(5800.0);
    vec3 c = blackbodyRaw(t) / ref;
    float m = std::max(c.r, std::max(c.g, c.b));
    return c / m;
}

void mainSequence(double M, float& lum, float& radius, float& temp) {
    double L;
    if (M < 0.43) L = 0.23 * std::pow(M, 2.3);
    else if (M < 2.0) L = std::pow(M, 4.0);
    else if (M < 55.0) L = 1.4 * std::pow(M, 3.5);
    else L = 32000.0 * M;
    double R = M < 1.0 ? std::pow(M, 0.8) : std::pow(M, 0.57);
    lum = (float)L;
    radius = (float)R;
    temp = (float)(5772.0 * std::pow(L / (R * R), 0.25));
}

static double imfMass(Rng& r, double m1, double m2, double alpha) {
    double a = 1.0 - alpha;
    double u = r.uniform();
    return std::pow(u * (std::pow(m2, a) - std::pow(m1, a)) + std::pow(m1, a), 1.0 / a);
}

static void setGiant(StarDesc& s, double L, double T, double M) {
    s.lum = (float)L;
    s.temp = (float)T;
    s.mass = (float)M;
    s.radius = (float)(std::sqrt(L) / std::pow(T / 5772.0, 2.0));
}

static void sampleStar(int cls, Rng& r, double youngRatio, StarDesc& s) {
    auto ms = [&](double M) {
        s.kind = StarKind::MainSequence;
        s.mass = (float)M;
        mainSequence(M, s.lum, s.radius, s.temp);
        // Age spread along the main sequence.
        double age = r.uniform();
        s.lum *= (float)(0.85 + 0.6 * age);
        s.radius *= (float)(0.92 + 0.25 * age);
        s.temp = (float)(5772.0 * std::pow(s.lum / (s.radius * s.radius), 0.25));
    };
    switch (cls) {
    case 0:
        if (r.chance(0.08)) {
            s.kind = StarKind::WhiteDwarf;
            s.mass = (float)r.range(0.5, 1.0);
            s.radius = (float)(0.0126 * std::pow(s.mass / 0.6, -1.0 / 3.0));
            s.temp = (float)r.logUniform(4000, 28000);
            s.lum = (float)(s.radius * s.radius * std::pow(s.temp / 5772.0, 4.0));
        } else ms(imfMass(r, 0.08, 0.45, 1.3));
        break;
    case 1: ms(imfMass(r, 0.45, 0.8, 2.3)); break;
    case 2: ms(imfMass(r, 0.8, 1.4, 2.3)); break;
    case 3:
        if (r.chance(0.55)) ms(imfMass(r, 1.4, 2.1, 2.3));
        else {
            setGiant(s, r.logUniform(30, 250), r.range(3900, 5100), r.range(0.9, 2.5));
            s.kind = StarKind::Giant;
        }
        break;
    case 4:
        if (r.uniform() < youngRatio / (youngRatio + 0.5)) ms(imfMass(r, 2.1, 16.0, 2.35));
        else {
            bool blue = r.chance(0.15);
            setGiant(s, r.logUniform(300, 6000), blue ? r.range(9000, 18000) : r.range(3500, 5200), r.range(2.5, 8.0));
            s.kind = StarKind::BrightGiant;
        }
        break;
    default:
        if (r.chance(0.04)) { // (finished in compactStar)
            s.kind = r.chance(0.6) ? StarKind::NeutronStar : StarKind::BlackHole;
            if (s.kind == StarKind::NeutronStar) {
                s.mass = (float)r.range(1.2, 2.1);
                s.radius = 1.4e-5f;
                s.temp = (float)r.logUniform(1e5, 1e6);
                s.lum = (float)r.logUniform(0.01, 1.0);
            } else {
                s.mass = (float)r.range(5, 30);
                s.radius = (float)(2.0 * units::G * s.mass * units::M_SUN / (units::C * units::C) / units::R_SUN);
                s.temp = 0;
                s.lum = 0.0f;
            }
        } else if (r.uniform() < youngRatio / (youngRatio + 0.3)) {
            if (r.chance(0.5)) ms(imfMass(r, 16.0, 60.0, 2.35));
            else {
                setGiant(s, r.logUniform(3e4, 4e5), r.range(10000, 30000), r.range(15, 40));
                s.kind = StarKind::Supergiant;
            }
        } else {
            setGiant(s, r.logUniform(1.5e4, 2e5), r.range(3400, 4300), r.range(10, 25));
            s.kind = StarKind::Supergiant;
        }
        break;
    }
}

// Radius, temperature and visible light of a black hole or neutron star.
static void compactStar(StarDesc& s) {
    compact::Spec c = compact::spec(s.id, s.kind == StarKind::BlackHole, s.mass);
    s.radius = (float)(c.radius / units::R_SUN);
    s.temp = (float)c.temperature;
    s.lum = (float)(c.luminosity / units::L_SUN);
}

std::vector<StarDesc> generateSector(const Galaxy& g, int cls, const ivec3& key) {
    std::vector<StarDesc> out;
    const StarClassInfo& ci = kStarClasses[cls];
    const int SUB = 4;
    double sub = ci.sectorLy / SUB;
    double vol = sub * sub * sub;
    uint64_t sseed = hashCombine(g.id, (uint64_t)cls, hashCombine((uint64_t)(uint32_t)key.x, (uint64_t)(uint32_t)key.y,
                                                                      (uint64_t)(uint32_t)key.z));
    Rng r(sseed);
    dvec3 base = dvec3(key) * ci.sectorLy;
    // Skip sectors far outside the galaxy entirely.
    dvec3 c = base + dvec3(ci.sectorLy * 0.5);
    if (glm::length(c) > g.radius * 1.5 + ci.sectorLy) return out;
    double youngShare = cls == 4 ? 0.7 : (cls == 5 ? 0.9 : (cls == 3 ? 0.3 : 0.0));
    int idx = 0;
    for (int z = 0; z < SUB; z++)
        for (int y = 0; y < SUB; y++)
            for (int x = 0; x < SUB; x++) {
                dvec3 p0 = base + dvec3(x, y, z) * sub;
                double young = 0;
                double dens = g.density(p0 + dvec3(sub * 0.5), &young);
                double yr = dens > 1e-9 ? std::clamp(young / dens * 3.0, 0.0, 8.0) : 0.0;
                double pop = (1.0 - youngShare) + youngShare * yr;
                double lambda = g.starNorm * dens * ci.frac * pop * vol;
                int n = r.poisson(lambda);
                for (int i = 0; i < n; i++) {
                    StarDesc s;
                    s.id = hashCombine(sseed, (uint64_t)idx++);
                    s.galaxyId = g.id;
                    s.cls = (uint8_t)cls;
                    s.posLy = p0 + dvec3(r.uniform(), r.uniform(), r.uniform()) * sub;
                    Rng sr(s.id);
                    sampleStar(cls, sr, yr, s);
                    s.metal = (float)(sr.normal() * 0.25 - 0.3 * glm::length(s.posLy) / g.radius + 0.1);
                    if (s.kind == StarKind::BlackHole || s.kind == StarKind::NeutronStar) compactStar(s);
                    out.push_back(s);
                }
            }
    // Remnants of dead massive stars, from a stream of their own (so that the
    // living stars are the same with or without them).
    if (cls == 3) {
        Rng q(hashCombine(sseed, 0xDEADull));
        for (int z = 0; z < SUB; z++)
            for (int y = 0; y < SUB; y++)
                for (int x = 0; x < SUB; x++) {
                    dvec3 p0 = base + dvec3(x, y, z) * sub;
                    int n = q.poisson(g.starNorm * g.density(p0 + dvec3(sub * 0.5), nullptr) * 0.0026 * vol);
                    for (int i = 0; i < n; i++) {
                        StarDesc s;
                        s.id = hashCombine(sseed, 0xDEADull, (uint64_t)idx++);
                        s.galaxyId = g.id;
                        s.cls = (uint8_t)cls;
                        s.posLy = p0 + dvec3(q.uniform(), q.uniform(), q.uniform()) * sub;
                        bool bh = q.chance(0.25);
                        s.kind = bh ? StarKind::BlackHole : StarKind::NeutronStar;
                        s.mass = (float)(bh ? q.logUniform(4.0, 40.0) : q.range(1.2, 2.0));
                        compactStar(s);
                        out.push_back(s);
                    }
                }
    }
    // The giant black hole at the centre of the galaxy.
    if (cls == 5 && key == ivec3(0)) {
        out.push_back(galacticCentre(g));
    }
    return out;
}

StarDesc galacticCentre(const Galaxy& g) {
    StarDesc s;
    s.id = hashCombine(g.id, 0x5AB0ull);
    s.galaxyId = g.id;
    s.cls = 5;
    s.posLy = dvec3(0.01);
    s.kind = StarKind::BlackHole;
    Rng r(s.id);
    // Heavier in galaxies with bigger bulges.
    double bulge = g.type == GalaxyType::Elliptical ? 25.0 : g.type == GalaxyType::Lenticular ? 5.0 : g.type == GalaxyType::Irregular ? 0.03 : 1.0;
    s.mass = (float)std::clamp(5e6 * bulge * std::pow(g.radius / 50000.0, 2.0) * std::pow(10.0, r.normal() * 0.35), 5e4, 5e9);
    compactStar(s);
    return s;
}

StarField::StarField() : sh_(std::make_shared<Shared>()) {}

StarField::~StarField() = default;

void StarField::setGalaxy(const Galaxy* g) {
    if (g && hasGalaxy_ && g->id == galaxy_.id) return;
    if (!g && !hasGalaxy_) return;
    generation_++;
    loaded_.clear();
    requested_.clear();
    loadedList_.clear();
    starCount_ = 0;
    changed_ = true;
    hasGalaxy_ = g != nullptr;
    if (g) galaxy_ = *g;
}

void StarField::update(const dvec3& camLy) {
    // Integrate finished sectors.
    {
        std::lock_guard<std::mutex> lk(sh_->m);
        for (auto& [gen, sec] : sh_->done) {
            if (gen != generation_) continue;
            Key k{sec->cls, sec->key.x, sec->key.y, sec->key.z};
            if (!requested_.count(k)) continue;
            loaded_[k] = sec;
            changed_ = true;
        }
        sh_->done.clear();
    }
    if (!hasGalaxy_) return;

    // Adapt the load radius to the local density so the star count stays bounded.
    double localDens = galaxy_.starDensity(camLy);
    double target = std::clamp(std::cbrt(0.004 / std::max(localDens, 1e-7)), 0.35, 1.6);
    if (std::abs(target / radiusScale_ - 1.0) > 0.25) radiusScale_ = target;

    std::vector<std::pair<double, Key>> wanted;
    for (int cls = 0; cls < STAR_CLASSES; cls++) {
        const StarClassInfo& ci = kStarClasses[cls];
        double radius = ci.loadRadius * ci.sectorLy * radiusScale_;
        ivec3 cc = ivec3(glm::floor(camLy / ci.sectorLy));
        int R = (int)std::ceil(radius / ci.sectorLy) + 1;
        for (int z = -R; z <= R; z++)
            for (int y = -R; y <= R; y++)
                for (int x = -R; x <= R; x++) {
                    ivec3 k = cc + ivec3(x, y, z);
                    dvec3 center = (dvec3(k) + 0.5) * ci.sectorLy;
                    double d = glm::length(center - camLy);
                    if (d > radius + ci.sectorLy * 0.87) continue;
                    if (glm::length(center) > galaxy_.radius * 1.5 + ci.sectorLy) continue;
                    wanted.push_back({d / ci.sectorLy, Key{cls, k.x, k.y, k.z}});
                }
    }
    std::sort(wanted.begin(), wanted.end(), [](auto& a, auto& b) { return a.first < b.first; });

    std::unordered_map<Key, bool, KeyHash> want;
    for (auto& [d, k] : wanted) want[k] = true;

    // Evict sectors that are no longer wanted (with hysteresis via the +1 ring).
    for (auto it = loaded_.begin(); it != loaded_.end();) {
        if (!want.count(it->first)) {
            requested_.erase(it->first);
            it = loaded_.erase(it);
            changed_ = true;
        } else ++it;
    }
    for (auto it = requested_.begin(); it != requested_.end();) {
        if (!want.count(it->first) && !loaded_.count(it->first)) it = requested_.erase(it);
        else ++it;
    }

    int submitted = 0;
    for (auto& [d, k] : wanted) {
        if (requested_.count(k)) continue;
        if (sh_->pending.load() > 256 || submitted > 128) break;
        requested_[k] = true;
        submitted++;
        sh_->pending++;
        auto g = std::make_shared<Galaxy>(galaxy_);
        uint64_t gen = generation_;
        auto sh = sh_;
        Key kk = k;
        JobSystem::get().submit([sh, g, gen, kk]() {
            auto sec = std::make_shared<StarSector>();
            sec->cls = kk.cls;
            sec->key = ivec3(kk.x, kk.y, kk.z);
            sec->stars = generateSector(*g, kk.cls, sec->key);
            std::lock_guard<std::mutex> lk(sh->m);
            sh->done.push_back({gen, sec});
            sh->pending--;
        }, 1);
    }

    if (changed_) {
        loadedList_.clear();
        starCount_ = 0;
        for (auto& [k, s] : loaded_) {
            loadedList_.push_back(s);
            starCount_ += s->stars.size();
        }
    }
}

const StarDesc* StarField::nearest(const dvec3& p, double maxLy, double minLum) const {
    const StarDesc* best = nullptr;
    double bd = maxLy * maxLy;
    for (auto& s : loadedList_)
        for (auto& st : s->stars) {
            if (st.lum < minLum) continue;
            double d = glm::length2(st.posLy - p);
            if (d < bd) {
                bd = d;
                best = &st;
            }
        }
    return best;
}

const StarDesc* StarField::findById(uint64_t id) const {
    for (auto& s : loadedList_)
        for (auto& st : s->stars)
            if (st.id == id) return &st;
    return nullptr;
}
