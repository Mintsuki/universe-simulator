#include "system/system.h"
#include "system/small_bodies.h"
#include "system/compact.h"
#include "system/stability.h"
#include "universe/names.h"
#include "core/rng.h"
#include "core/log.h"
#include <algorithm>
#include <map>

using namespace units;

const char* bodyTypeName(BodyType t) {
    switch (t) {
    case BodyType::Star: return "Star";
    case BodyType::GasGiant: return "Gas giant";
    case BodyType::IceGiant: return "Ice giant";
    case BodyType::Terrestrial: return "Terrestrial world";
    case BodyType::Ocean: return "Ocean world";
    case BodyType::Desert: return "Desert world";
    case BodyType::Ice: return "Ice world";
    case BodyType::Barren: return "Barren world";
    case BodyType::Volcanic: return "Volcanic world";
    case BodyType::Lava: return "Lava world";
    case BodyType::Venusian: return "Greenhouse world";
    case BodyType::Asteroid: return "Asteroid";
    case BodyType::Comet: return "Comet";
    case BodyType::Titan: return "Hydrocarbon world";
    default: return "Body";
    }
}

const char* bodyTypeDescription(const Body& b) {
    switch (b.type) {
    case BodyType::Star:
        switch (b.star.kind) {
        case StarKind::MainSequence: return "Fusing hydrogen in its core";
        case StarKind::Giant:
        case StarKind::BrightGiant: return "Swollen star that has used up the hydrogen in its core";
        case StarKind::Supergiant: return "Massive star near the end of its life";
        case StarKind::WhiteDwarf: return "Cooling core of a dead star";
        case StarKind::NeutronStar: return b.diskOuter > 0 ? "Collapsed core of a massive star, feeding on a companion" : "Collapsed core of a massive star";
        case StarKind::BlackHole:
            return b.mass > 1e3 * units::M_SUN ? "Supermassive black hole at the heart of the galaxy"
                   : b.diskOuter > 0           ? "Collapsed star, feeding on a companion"
                                               : "Collapsed star, dark and alone";
        }
        return starKindName(b.star.kind);
    case BodyType::GasGiant: return "Hydrogen-helium giant with banded cloud decks";
    case BodyType::IceGiant: return "Ice giant with a deep methane-tinted atmosphere";
    case BodyType::Terrestrial: return b.surf.life ? "Temperate world with oceans, rivers and life" : "Temperate world with oceans and rivers";
    case BodyType::Ocean: return "Global ocean dotted with islands";
    case BodyType::Desert: return "Dry world of dust, dunes and ancient river beds";
    case BodyType::Ice: return "Frozen world with a cracked ice crust";
    case BodyType::Barren: return "Airless, heavily cratered rock";
    case BodyType::Asteroid:
        switch (b.smallKind) {
        case SmallKind::IrregularMoon: return "Irregular moon, caught in passing long ago";
        case SmallKind::InnerMoon: return "Small moon close to its planet";
        case SmallKind::Trojan: return "Asteroid sharing the orbit of a giant planet";
        case SmallKind::Stray: return "Asteroid on an orbit that crosses those of planets";
        case SmallKind::Distant: return "Icy body beyond the planets, left over from their making";
        default: return "Asteroid, a piece left over from the making of the planets";
        }
    case BodyType::Comet:
        return b.smallKind == SmallKind::LongComet ? "Comet from the far edge of the system" : "Comet that comes back every few years";
    case BodyType::Volcanic: return "Tidally heated world covered in sulfur and lava flows";
    case BodyType::Lava: return "Molten surface under a scorching sun";
    case BodyType::Venusian: return "Runaway greenhouse under an opaque cloud deck";
    case BodyType::Titan: return "Hydrocarbon lakes beneath an orange haze";
    default: return "";
    }
}

dquat Body::orientation(double t) const {
    double ang = std::fmod(TAU * t / rotPeriod, TAU) + rotPhase;
    dquat q = axisFrame * glm::angleAxis(ang, dvec3(0, 0, 1));
    if (tumblePeriod != 0) q = glm::angleAxis(std::fmod(TAU * t / tumblePeriod, TAU), tumbleAxis) * q;
    return q;
}

static dquat randomQuat(Rng& r) {
    double u1 = r.uniform(), u2 = r.uniform(), u3 = r.uniform();
    double a = std::sqrt(1 - u1), b = std::sqrt(u1);
    return glm::normalize(dquat(a * std::sin(TAU * u2), a * std::cos(TAU * u2), b * std::sin(TAU * u3), b * std::cos(TAU * u3)));
}

static dquat quatFromZ(const dvec3& z) {
    dmat3 m = basisFromZ(glm::normalize(z));
    return glm::quat_cast(m);
}

// Orbital elements -> state vector in the reference frame (z = reference normal).
static void keplerToState(double mu, double a, double e, double inc, double lan, double argp, double M, dvec3& r, dvec3& v) {
    double E = M;
    for (int it = 0; it < 30; it++) {
        double dE = (E - e * std::sin(E) - M) / (1.0 - e * std::cos(E));
        E -= dE;
        if (std::abs(dE) < 1e-14) break;
    }
    double cE = std::cos(E), sE = std::sin(E);
    double sq = std::sqrt(1.0 - e * e);
    double rr = a * (1.0 - e * cE);
    dvec3 p(a * (cE - e), a * sq * sE, 0.0);
    double k = std::sqrt(mu * a) / rr;
    dvec3 vel(-k * sE, k * sq * cE, 0.0);
    dquat q = glm::angleAxis(lan, dvec3(0, 0, 1)) * glm::angleAxis(inc, dvec3(1, 0, 0)) * glm::angleAxis(argp, dvec3(0, 0, 1));
    r = q * p;
    v = q * vel;
}

static double rockyRadius(double me) {
    if (me < 2.0) return R_EARTH * std::pow(me, 0.28);
    return R_EARTH * std::pow(2.0, 0.28) * std::pow(me / 2.0, 0.5);
}

static vec3 jitter(Rng& r, vec3 c, float amt) {
    return glm::clamp(c * vec3((float)r.range(1 - amt, 1 + amt), (float)r.range(1 - amt, 1 + amt), (float)r.range(1 - amt, 1 + amt)), vec3(0.0f), vec3(1.0f));
}

static double scaleHeight(double tempK, double gravity, double mu) {
    return 8.314 * tempK / (mu * 1e-3 * gravity);
}

// Fill in surface and atmosphere parameters for a body of a given type.
static void configureBody(Body& b, Rng& r, double teq) {
    SurfaceParams& s = b.surf;
    Atmosphere& a = b.atm;
    s.seed = (uint32_t)r.next();
    double g = b.gm() / (b.radius * b.radius);
    double me = b.mass / M_EARTH;
    s.mountainHeight = (float)(std::clamp(9.81 / g, 0.4, 4.0) * r.range(3500, 8000));
    s.plates = r.irange(7, 18);
    s.continentScale = (float)r.range(0.7, 1.4);
    double tSurf = teq;

    // Atmosphere from its column density relative to Earth's (what sets how
    // hazy it looks) and its scale height.
    auto earthAtm = [&](double pressure, double tK, double mu) {
        a.present = true;
        double H = scaleHeight(tK, g, mu);
        a.scaleHeightR = H;
        a.scaleHeightM = H * 0.15;
        a.pressure = pressure;
        // Density at the datum relative to Earth's sea level.
        double rho = pressure * (288.0 / std::max(tK, 50.0)) * (mu / 29.0);
        // (For the colours of a screen, not for light of 680, 550 and 440 nm as in most tables: the red of a screen
        // is scattered more.)
        a.rayleigh = vec3(7.3e-6f, 13.8e-6f, 33.3e-6f) * (float)rho;
        a.mie = vec3(3.996e-6f) * (float)rho;
        a.mieAbsorb = vec3(0.44e-6f) * (float)rho;
        a.mieG = 0.8f;
        a.height = std::min(H * 10.0, b.radius * 0.25);
    };
    // Pressure giving a chosen column (Earth = 1) for a given temperature.
    auto pressureForColumn = [&](double column, double tK, double mu) {
        double H = scaleHeight(tK, g, mu);
        double rho = column * 8000.0 / H;
        return rho * std::max(tK, 50.0) / 288.0 * 29.0 / mu;
    };

    switch (b.type) {
    case BodyType::Terrestrial:
    case BodyType::Ocean: {
        bool ocean = b.type == BodyType::Ocean;
        double column = r.range(0.6, 1.5);
        tSurf = teq + 33.0 * std::pow(column, 0.4);
        double p = pressureForColumn(column, tSurf, 29.0);
        earthAtm(p, tSurf, 29.0);
        // (The red of a screen lies where ozone absorbs most. With the values of the tables too much of it is left,
        // and the rim of the planet turns pink.)
        a.ozone = vec3(2.66e-6f, 1.79e-6f, 0.05e-6f) * (float)p;
        a.fineHaze = vec3(0.0f, 6.4e-6f, 14.4e-6f) * (float)p; // (this makes evenings golden)
        a.clouds = true;
        a.cloudCover = (float)(ocean ? r.range(0.55, 0.8) : r.range(0.4, 0.65));
        a.cloudHeight = (float)r.range(1500, 3500);
        a.cloudThickness = 6500.0f + 0.6f * (float)r.range(3000, 7000); // to the tops of the tallest storms
        a.stormFrequency = (float)r.range(0.3, 1.0);
        a.windSpeed = (float)r.range(0.6, 1.5);
        s.liquid = 1;
        s.waterFraction = (float)(ocean ? r.range(0.93, 0.985) : r.range(0.35, 0.8));
        s.erosion = 1.0f;
        s.rainfall = (float)r.range(0.7, 1.3);
        s.life = b.type == BodyType::Terrestrial ? r.chance(0.85) : r.chance(0.5);
        s.meanTempC = (float)(tSurf - 273.15);
        s.tempRangeC = (float)r.range(45, 75);
        s.rockColor = jitter(r, vec3(0.42f, 0.38f, 0.33f), 0.15f);
        s.rockColor2 = jitter(r, vec3(0.28f, 0.25f, 0.22f), 0.15f);
        s.sandColor = jitter(r, vec3(0.78f, 0.7f, 0.52f), 0.1f);
        s.liquidColor = jitter(r, vec3(0.012f, 0.05f, 0.11f), 0.25f);
        double hue = r.uniform();
        if (hue < 0.75) s.vegColor = jitter(r, vec3(0.10f, 0.20f, 0.05f), 0.25f);
        else if (hue < 0.85) s.vegColor = jitter(r, vec3(0.22f, 0.08f, 0.16f), 0.2f); // purple
        else if (hue < 0.93) s.vegColor = jitter(r, vec3(0.30f, 0.12f, 0.04f), 0.2f); // rust
        else s.vegColor = jitter(r, vec3(0.05f, 0.18f, 0.16f), 0.2f);                // teal
        break;
    }
    case BodyType::Desert: {
        bool hot = teq > 300;
        double p = hot ? r.logUniform(0.3, 4.0) : r.logUniform(0.004, 0.4);
        tSurf = teq + (hot ? 40.0 * std::pow(p, 0.4) : 5.0);
        earthAtm(p, tSurf, hot ? 35.0 : 43.0);
        // Suspended dust: warm forward scattering, absorbs blue. Set by its
        // vertical optical depth so the surface stays visible.
        a.scaleHeightM = a.scaleHeightR * 0.8;
        double tau = r.range(0.05, 0.45);
        float bm = (float)(tau / a.scaleHeightM);
        a.mie = vec3(1.0f, 0.75f, 0.5f) * bm;
        a.mieAbsorb = vec3(0.3f, 0.6f, 1.0f) * bm * 0.5f;
        a.mieG = 0.7f;
        a.clouds = r.chance(0.5);
        a.cloudCover = (float)r.range(0.03, 0.15);
        a.cloudHeight = 8000;
        a.cloudThickness = 3000;
        s.liquid = 0;
        s.waterFraction = 0;
        s.erosion = (float)r.range(0.3, 0.9); // ancient rivers
        s.rainfall = 0.6f;
        s.craterDensity = (float)r.range(0.1, 0.5);
        s.meanTempC = (float)(tSurf - 273.15);
        s.tempRangeC = (float)r.range(50, 90);
        s.iceCap = hot ? 0.0f : (float)r.range(0.0, 0.6);
        double t = r.uniform();
        vec3 base = t < 0.5 ? vec3(0.49f, 0.31f, 0.195f) : (t < 0.8 ? vec3(0.57f, 0.46f, 0.32f) : vec3(0.48f, 0.42f, 0.38f));
        s.rockColor = jitter(r, base, 0.12f);
        s.rockColor2 = jitter(r, base * 0.6f, 0.12f);
        s.sandColor = jitter(r, glm::min(base * 1.25f, vec3(1.0f)), 0.1f);
        break;
    }
    case BodyType::Venusian: {
        double p = r.logUniform(30, 120);
        tSurf = teq + 400.0;
        earthAtm(std::min(p, 8.0), tSurf, 44.0);
        a.pressure = p;
        a.mie = vec3(1.0f, 0.9f, 0.65f) * 4e-5f;
        a.mieAbsorb = vec3(0.2f, 0.35f, 0.8f) * 1e-5f;
        a.scaleHeightM = a.scaleHeightR * 1.5;
        a.clouds = true;
        a.opaqueDeck = true;
        a.cloudCover = 1.0f;
        a.cloudHeight = (float)r.range(40000, 55000);
        a.cloudThickness = 15000;
        a.cloudColor = jitter(r, vec3(0.95f, 0.88f, 0.68f), 0.06f);
        a.height = std::max(a.height, (double)a.cloudHeight + 25000.0);
        s.liquid = 0;
        s.erosion = 0.1f;
        s.volcanism = 0.3f;
        s.craterDensity = 0.05f;
        s.meanTempC = (float)(tSurf - 273.15);
        s.tempRangeC = 5;
        s.rockColor = jitter(r, vec3(0.35f, 0.28f, 0.2f), 0.1f);
        s.rockColor2 = s.rockColor * 0.6f;
        s.sandColor = s.rockColor * 1.2f;
        break;
    }
    case BodyType::Titan: {
        double p = r.logUniform(0.5, 3.0);
        tSurf = std::max(teq, 70.0) + 8.0;
        earthAtm(p, tSurf, 28.0);
        a.scaleHeightR = std::min(a.scaleHeightR, b.radius * 0.03);
        a.mie = vec3(0.95f, 0.6f, 0.25f) * 3e-5f * (float)p;
        a.mieAbsorb = vec3(0.4f, 0.9f, 1.6f) * 3e-5f * (float)p;
        a.scaleHeightM = a.scaleHeightR * 1.2;
        a.height = std::min(a.scaleHeightR * 10.0, b.radius * 0.3);
        a.mieG = 0.65f;
        a.clouds = true;
        a.cloudCover = 0.5f; // where storms break out (see cloud_gen.comp)
        a.cloudHeight = 15000;
        a.cloudThickness = 5000;
        s.liquid = 2;
        s.waterFraction = (float)r.range(0.03, 0.2);
        s.erosion = 0.8f;
        s.rainfall = 0.5f;
        s.meanTempC = (float)(tSurf - 273.15);
        s.tempRangeC = 4;
        s.rockColor = jitter(r, vec3(0.32f, 0.22f, 0.12f), 0.15f);
        s.rockColor2 = jitter(r, vec3(0.18f, 0.13f, 0.08f), 0.15f);
        s.sandColor = jitter(r, vec3(0.4f, 0.28f, 0.15f), 0.1f);
        s.liquidColor = vec3(0.01f, 0.01f, 0.008f);
        break;
    }
    case BodyType::Ice: {
        if (me > 0.05 && r.chance(0.35)) {
            earthAtm(r.logUniform(0.001, 0.05), teq, 28.0);
            a.mie *= 0.2f;
        }
        s.liquid = 0;
        s.craterDensity = (float)r.range(0.05, 0.5);
        s.erosion = 0.0f;
        s.meanTempC = (float)(teq - 273.15);
        s.tempRangeC = 30;
        s.iceCap = 1.0f;
        s.mountainHeight *= 0.4f;
        s.iceColor = jitter(r, vec3(0.88f, 0.9f, 0.92f), 0.06f);
        s.rockColor = jitter(r, vec3(0.6f, 0.45f, 0.35f), 0.2f); // lineae
        s.rockColor2 = jitter(r, vec3(0.75f, 0.78f, 0.82f), 0.1f);
        s.sandColor = s.iceColor;
        break;
    }
    case BodyType::Barren: {
        s.liquid = 0;
        s.craterDensity = (float)r.range(0.6, 1.0);
        s.erosion = 0.0f;
        s.meanTempC = (float)(teq - 273.15);
        s.tempRangeC = 100;
        double t = r.uniform();
        vec3 base = t < 0.6 ? vec3(0.2f, 0.195f, 0.19f) : (t < 0.85 ? vec3(0.24f, 0.2f, 0.16f) : vec3(0.17f, 0.17f, 0.18f));
        s.rockColor = jitter(r, base, 0.08f);
        s.rockColor2 = s.rockColor * 0.5f; // maria
        s.sandColor = s.rockColor * 1.15f;
        break;
    }
    case BodyType::Volcanic: {
        s.liquid = 0;
        s.volcanism = (float)r.range(0.5, 1.0);
        s.craterDensity = 0.0f;
        s.erosion = 0.0f;
        s.meanTempC = (float)(teq - 273.15);
        s.rockColor = jitter(r, vec3(0.82f, 0.72f, 0.32f), 0.12f);
        s.rockColor2 = jitter(r, vec3(0.6f, 0.3f, 0.12f), 0.15f);
        s.sandColor = jitter(r, vec3(0.9f, 0.88f, 0.75f), 0.05f);
        break;
    }
    case BodyType::Lava: {
        if (me > 0.2 && r.chance(0.35)) {
            earthAtm(r.logUniform(0.005, 0.1), teq, 40.0);
            a.mie = vec3(1.0f, 0.6f, 0.3f) * (float)(0.03 / std::max(a.scaleHeightM, 1.0));
        }
        s.liquid = 3;
        s.waterFraction = (float)r.range(0.2, 0.7);
        s.volcanism = 1.0f;
        s.erosion = 0.2f;
        s.craterDensity = 0.0f;
        s.meanTempC = (float)(teq - 273.15);
        s.rockColor = jitter(r, vec3(0.1f, 0.09f, 0.085f), 0.1f);
        s.rockColor2 = vec3(0.05f);
        s.sandColor = vec3(0.15f, 0.12f, 0.1f);
        s.liquidColor = vec3(1.0f, 0.35f, 0.06f);
        break;
    }
    case BodyType::GasGiant: {
        double H = scaleHeight(std::max(teq, 100.0), g, 2.3);
        a.present = true;
        a.pressure = 1.0;
        a.scaleHeightR = H;
        a.scaleHeightM = H;
        // Thin haze above the cloud tops: set by optical depth, not column mass.
        a.rayleigh = vec3(5.802e-6f, 13.558e-6f, 33.1e-6f) * (float)(0.25 / (33.1e-6 * H));
        a.mie = vec3(0.04f / (float)H);
        a.mieAbsorb = vec3(0.0f);
        a.scaleHeightM = H * 0.5;
        a.height = H * 8.0;
        double t = r.uniform();
        bool hot = teq > 700;
        vec3 c0, c1, c2, c3;
        if (hot) { c0 = {0.55f, 0.4f, 0.32f}; c1 = {0.28f, 0.16f, 0.12f}; c2 = {0.7f, 0.45f, 0.3f}; c3 = {0.2f, 0.12f, 0.14f}; }
        else if (t < 0.45) { c0 = {0.92f, 0.87f, 0.78f}; c1 = {0.76f, 0.6f, 0.45f}; c2 = {0.58f, 0.42f, 0.32f}; c3 = {0.85f, 0.6f, 0.4f}; }
        else if (t < 0.75) { c0 = {0.93f, 0.86f, 0.66f}; c1 = {0.85f, 0.75f, 0.52f}; c2 = {0.78f, 0.68f, 0.5f}; c3 = {0.9f, 0.8f, 0.6f}; }
        else if (t < 0.9) { c0 = {0.75f, 0.78f, 0.82f}; c1 = {0.55f, 0.6f, 0.7f}; c2 = {0.68f, 0.62f, 0.58f}; c3 = {0.45f, 0.5f, 0.62f}; }
        else { c0 = {0.88f, 0.75f, 0.7f}; c1 = {0.7f, 0.45f, 0.4f}; c2 = {0.55f, 0.35f, 0.38f}; c3 = {0.9f, 0.85f, 0.8f}; }
        s.bandColors[0] = jitter(r, c0, 0.06f);
        s.bandColors[1] = jitter(r, c1, 0.08f);
        s.bandColors[2] = jitter(r, c2, 0.08f);
        s.bandColors[3] = jitter(r, c3, 0.08f);
        s.bandCount = (float)r.range(8, 20);
        s.turbulence = (float)r.range(0.6, 1.4);
        s.storms = r.irange(0, 3);
        break;
    }
    case BodyType::IceGiant: {
        double H = scaleHeight(std::max(teq, 60.0), g, 2.6);
        a.present = true;
        a.pressure = 1.0;
        a.scaleHeightR = H;
        a.scaleHeightM = H;
        a.rayleigh = vec3(5.802e-6f, 13.558e-6f, 33.1e-6f) * (float)(0.6 / (33.1e-6 * H));
        a.ozone = vec3(3.0f, 0.8f, 0.1f) * (float)(0.3 / H); // methane absorbs red
        a.mie = vec3(0.02f / (float)H);
        a.height = H * 8.0;
        bool deep = r.chance(0.5);
        vec3 c0 = deep ? vec3(0.3f, 0.5f, 0.85f) : vec3(0.6f, 0.82f, 0.88f);
        s.bandColors[0] = jitter(r, c0, 0.05f);
        s.bandColors[1] = jitter(r, c0 * 0.88f, 0.05f);
        s.bandColors[2] = jitter(r, glm::min(c0 * 1.1f, vec3(1.0f)), 0.05f);
        s.bandColors[3] = vec3(0.95f);
        s.bandCount = (float)r.range(4, 9);
        s.turbulence = (float)r.range(0.3, 0.8);
        s.storms = r.irange(0, 2);
        break;
    }
    default: break;
    }
    b.temperature = tSurf;

    // Geology mix, drawn from its own stream so the rest of the system stays as it was.
    Rng gr(hashCombine(s.seed, 0x6e0109ull));
    s.hills = (float)gr.range(0.15, 1.0);
    s.plateaus = (float)gr.range(0.0, 1.0);
    s.plateaus *= s.plateaus;
    s.terraces = (float)gr.range(0.0, 1.0);
    s.volcanoes = (float)gr.range(0.0, 0.07);
    switch (b.type) {
    case BodyType::Ocean: s.volcanoes = (float)gr.range(0.04, 0.16); break; // island arcs
    case BodyType::Desert:
        s.plateaus = std::max(s.plateaus, (float)gr.range(0.3, 0.9));
        s.terraces = (float)gr.range(0.4, 1.0);
        s.volcanoes = (float)gr.range(0.0, 0.12);
        break;
    case BodyType::Volcanic:
        s.volcanoes = (float)gr.range(0.25, 0.5);
        s.plateaus *= 0.5f;
        break;
    case BodyType::Lava: s.volcanoes = (float)gr.range(0.15, 0.35); break;
    case BodyType::Venusian:
        s.volcanoes = (float)gr.range(0.1, 0.3);
        s.plateaus = (float)gr.range(0.2, 0.7);
        break;
    case BodyType::Barren:
        // No wind or water to carve tables and steps out of the rock.
        s.volcanoes *= 0.5f;
        s.plateaus = 0.0f;
        s.terraces = 0.0f;
        break;
    case BodyType::Ice:
        s.volcanoes = 0.0f;
        s.terraces *= 0.4f;
        break;
    case BodyType::Titan: s.volcanoes = (float)gr.range(0.0, 0.05); break;
    default: break;
    }
}

static BodyType classifyRocky(Rng& r, double me, double teq, bool moonOfGiant, double moonDistRadii) {
    if (teq > 1000) return BodyType::Lava;
    if (moonOfGiant && moonDistRadii < 8.0 && r.chance(0.55)) return BodyType::Volcanic;
    if (me < 0.06) {
        if (teq < 170) {
            if (me > 0.015 && teq < 130 && r.chance(0.2)) return BodyType::Titan;
            return r.chance(0.6) ? BodyType::Ice : BodyType::Barren;
        }
        return BodyType::Barren;
    }
    if (teq > 340) return (me > 0.4 && r.chance(0.6)) ? BodyType::Venusian : BodyType::Desert;
    if (teq > 285) return r.chance(0.7) ? BodyType::Desert : BodyType::Ocean;
    if (teq > 212) {
        double x = r.uniform();
        if (x < 0.6) return BodyType::Terrestrial;
        if (x < 0.78) return BodyType::Ocean;
        return BodyType::Desert;
    }
    if (teq > 100) {
        double x = r.uniform();
        if (x < 0.45) return BodyType::Desert;
        if (x < 0.8) return BodyType::Ice;
        return BodyType::Titan;
    }
    return r.chance(0.75) ? BodyType::Ice : BodyType::Titan;
}

static Body makeStarBody(const StarDesc& s, Rng& r) {
    Body b;
    b.type = BodyType::Star;
    b.star = s;
    b.id = s.id;
    b.name = s.name();
    b.mass = s.mass * M_SUN;
    b.radius = std::max((double)s.radius * R_SUN, 2e3);
    b.luminosity = s.lum * L_SUN;
    b.temperature = s.temp;
    b.level = 0;
    b.rotPeriod = s.kind == StarKind::NeutronStar ? r.range(0.05, 2.0) :
                  s.kind == StarKind::WhiteDwarf ? r.range(3600, 86400) :
                  r.range(10, 40) * DAY * std::max(1.0, (double)s.radius);
    if (s.kind == StarKind::NeutronStar || s.kind == StarKind::BlackHole) {
        compact::Spec c = compact::spec(s.id, s.kind == StarKind::BlackHole, s.mass);
        b.radius = c.radius;
        b.temperature = c.temperature;
        b.luminosity = c.luminosity;
        if (c.period > 0) b.rotPeriod = c.period;
        b.spin = c.spin;
        b.diskInner = c.diskInner;
        b.diskOuter = c.diskOuter;
        b.mdot = c.mdot;
        b.eddington = c.eddington;
        b.jet = (float)c.jet;
        b.magTilt = c.magTilt;
    }
    return b;
}

std::unique_ptr<StarSystem> StarSystem::generate(const StarDesc& s, const BigPos& origin, double t, bool small) {
    auto sys = std::make_unique<StarSystem>();
    sys->star = s;
    sys->origin = origin;
    sys->time = t;
    Rng r(hashCombine(s.id, 0x5157E3ull));
    dquat sysRot = randomQuat(r);
    dvec3 sysN = sysRot * dvec3(0, 0, 1);

    Body A = makeStarBody(s, r);
    A.axisFrame = quatFromZ(sysRot * glm::angleAxis(r.rayleigh(0.1), dvec3(1, 0, 0)) * dvec3(0, 0, 1));
    A.spinAxis = A.axisFrame * dvec3(0, 0, 1);
    sys->bodies.push_back(A);

    // Companion star.
    bool remnant = s.kind == StarKind::WhiteDwarf || s.kind == StarKind::NeutronStar || s.kind == StarKind::BlackHole;
    double binProb = remnant ? 0.15 : std::clamp(0.25 + 0.15 * std::log10(std::max((double)s.mass, 0.1)) + 0.1, 0.15, 0.6);
    double sepB = 0, eccB = 0, partB = 0; // the second star: how far, on what an orbit, its part of the mass
    bool circumbinary = false;
    double totalStarMass = A.mass;
    double totalLum = s.lum;
    // Black holes and neutron stars fed by a companion, or at the heart of a galaxy.
    bool isCompact = s.kind == StarKind::BlackHole || s.kind == StarKind::NeutronStar;
    compact::Spec cs;
    if (isCompact) cs = compact::spec(s.id, s.kind == StarKind::BlackHole, s.mass);
    bool super = s.kind == StarKind::BlackHole && s.mass > compact::SUPERMASSIVE;
    auto addStar = [&](double massSun, double a, double e, double inc, uint64_t salt, const char* tag, Rng& q) {
        StarDesc c;
        c.galaxyId = s.galaxyId;
        c.posLy = s.posLy;
        c.kind = StarKind::MainSequence;
        c.mass = (float)massSun;
        mainSequence(massSun, c.lum, c.radius, c.temp);
        c.id = hashCombine(s.id, salt);
        Body B = makeStarBody(c, q);
        B.name = s.name() + tag;
        double mu = units::G * (sys->bodies[0].mass + B.mass);
        dvec3 rr, vv;
        keplerToState(mu, a, e, inc, q.uniform() * TAU, q.uniform() * TAU,
                      std::fmod(q.uniform() * TAU + t * std::sqrt(mu / (a * a * a)), TAU), rr, vv);
        rr = sysRot * rr;
        vv = sysRot * vv;
        double fa = super ? 0.0 : B.mass / (A.mass + B.mass);
        sys->bodies[0].pos -= rr * fa;
        sys->bodies[0].vel -= vv * fa;
        B.pos = rr * (1.0 - fa);
        B.vel = vv * (1.0 - fa);
        B.parent = 0;
        B.sma = a;
        B.ecc = e;
        B.inc = inc;
        B.axisFrame = quatFromZ(sysN);
        B.spinAxis = sysN;
        if (!super) { // so close to the hole it always shows it the same face
            B.tidallyLocked = true;
            B.rotPeriod = TAU / std::sqrt(mu / (a * a * a));
        }
        sys->bodies.push_back(B);
    };
    if (isCompact && (cs.donorMass > 0 || super)) {
        Rng q(hashCombine(s.id, 0xD0Aull));
        // The disk lies in the plane of the orbit, and the hole spins with it.
        sys->bodies[0].axisFrame = quatFromZ(sysN);
        sys->bodies[0].spinAxis = sysN;
        if (super) {
            // Young stars whipping round on long ellipses.
            double scale = AU * std::cbrt(s.mass / 4e6);
            for (int k = 0; k < 6; k++)
                addStar(q.range(3.0, 16.0), q.logUniform(250.0, 2500.0) * scale, q.range(0.3, 0.85), q.range(0.0, PI), 50 + (uint64_t)k,
                        (std::string(" S") + std::to_string(k + 1)).c_str(), q);
        } else {
            sepB = cs.separation;
            addStar(cs.donorMass, sepB, 0.0, 0.0, 2, " B", q);
            sys->bodies[0].name = s.name() + " A";
            circumbinary = true;
            totalStarMass += cs.donorMass * M_SUN;
            totalLum += sys->bodies.back().star.lum;
        }
    } else if (s.kind != StarKind::BlackHole && r.chance(binProb)) {
        StarDesc c = s;
        double q = r.range(0.1, 0.95);
        c.mass = (float)std::max(0.08, s.mass * q);
        if (s.kind == StarKind::MainSequence || r.chance(0.7)) {
            c.kind = StarKind::MainSequence;
            mainSequence(c.mass, c.lum, c.radius, c.temp);
        }
        c.id = hashCombine(s.id, 2);
        Body B = makeStarBody(c, r);
        B.name = s.name() + " B";
        sys->bodies[0].name = s.name() + " A";
        sepB = r.logUniform(0.04, 2000.0) * AU;
        double e = std::min(r.rayleigh(0.25), 0.8);
        if (sepB < 1.0 * AU) e *= 0.2;
        eccB = e;
        partB = B.mass / (A.mass + B.mass);
        double mu = units::G * (A.mass + B.mass);
        dvec3 rr, vv;
        keplerToState(mu, sepB, e, r.rayleigh(0.05), r.uniform() * TAU, r.uniform() * TAU,
                      std::fmod(r.uniform() * TAU + t * std::sqrt(mu / (sepB * sepB * sepB)), TAU), rr, vv);
        rr = sysRot * rr;
        vv = sysRot * vv;
        // Place both about their barycentre.
        double fa = B.mass / (A.mass + B.mass), fb = A.mass / (A.mass + B.mass);
        sys->bodies[0].pos = -rr * fa;
        sys->bodies[0].vel = -vv * fa;
        B.pos = rr * fb;
        B.vel = vv * fb;
        B.parent = 0;
        B.sma = sepB;
        B.ecc = e;
        B.axisFrame = quatFromZ(sysN);
        B.spinAxis = sysN;
        sys->bodies.push_back(B);
        circumbinary = sepB < 0.6 * AU;
        if (circumbinary) {
            totalStarMass += B.mass;
            totalLum += c.lum;
        }
    }

    // Planets
    double Ms = totalStarMass / M_SUN;
    double frost = 2.7 * std::sqrt(std::max(totalLum, 1e-4));
    double inner = std::max({0.02 * std::cbrt(Ms), 4.0 * sys->bodies[0].radius / AU, circumbinary ? 1.2 * stability::roundBoth(std::min(partB, 1.0 - partB), eccB) * sepB / AU : 0.0});
    double outer = 60.0 * std::sqrt(Ms);
    const double kept = !circumbinary && sepB > 0 ? 0.8 * std::max(stability::besideStar(partB, eccB), 0.0) * sepB / AU : 1e9; // (as far as the second star leaves alone)
    outer = std::min(outer, kept);
    if (s.kind == StarKind::Giant || s.kind == StarKind::BrightGiant || s.kind == StarKind::Supergiant)
        inner = std::max(inner, 8.0 * sys->bodies[0].radius / AU);
    double lambda = remnant ? 1.2 : 6.0 * std::clamp(1.0 + s.metal, 0.4, 1.8);
    int nPlanets = std::min(r.poisson(lambda), 12);
    if (super) nPlanets = 0;
    double a = inner * r.logUniform(1.0, 3.5);
    int pIdx = 0;
    double muStar = units::G * totalStarMass;
    std::vector<int> planetIdx;
    // Planets that drifted inwards together, while there was still gas, are often caught in step with each
    // other: chains of them, three rounds of the one to two of the next.
    Rng sr(hashCombine(s.id, 0x57E9ull));
    const bool chain = !circumbinary && sr.chance(0.3);
    std::vector<stability::Step> steps;
    // What a planet at a (AU) weighs, in Earths (1: gas giant, 2: ice giant).
    auto weigh = [&](Rng& pr, double a, int& kind) {
        kind = 0;
        if (a < frost) {
            if (a < 0.1 && pr.chance(0.05)) { kind = 1; return pr.logUniform(100, 1500); }
            return 0.04 * std::pow(10.0, pr.uniform() * 2.3);
        }
        if (a < frost * 6) {
            if (pr.chance(0.5 + 0.4 * s.metal)) { kind = 1; return pr.logUniform(40, 1800); }
            kind = 2;
            return pr.logUniform(8, 40);
        }
        if (pr.chance(0.5)) { kind = 2; return pr.logUniform(8, 30); }
        return pr.logUniform(0.005, 0.4);
    };
    for (int k = 0; k < nPlanets && a < outer; k++) {
        Body p;
        p.level = 1;
        p.parent = circumbinary ? -1 : 0;
        p.id = hashCombine(s.id, 100 + (uint64_t)k);
        Rng pr(p.id);
        int kind = 0, step = 0;
        double me = weigh(pr, a, kind), mostE = 0.35;
        if (!planetIdx.empty()) {
            const Body L = sys->bodies[planetIdx.back()];
            const double a1 = L.sma / AU;
            // In step with the one before, if that is about where it would be anyway ...
            if (chain && L.type != BodyType::GasGiant && sr.chance(0.85))
                for (int q : {3, 2, 1}) {
                    const double at = a1 * std::pow((q + 1.0) / q, 2.0 / 3.0);
                    if (at < 0.80 * a && q > 1) continue;
                    Rng again(p.id);
                    int kindThere = 0;
                    const double there = weigh(again, at, kindThere);
                    if (kindThere == 1 || stability::apart(a1, 0.02, L.mass, at, 0.02, there * M_EARTH, totalStarMass) < 5.5) continue;
                    step = q;
                    a = at, me = there, kind = kindThere, pr = again;
                    break;
                }
            // ... or else so far from it that neither ever upsets the other.
            for (; step == 0 && a < outer; a *= 1.02) {
                pr = Rng(p.id);
                me = weigh(pr, a, kind);
                const double need = stability::enough(kind == 1 || L.type == BodyType::GasGiant);
                if (stability::apart(a1, L.ecc, L.mass, a, 0.02, me * M_EARTH, totalStarMass) < need) continue;
                // (Its orbit may be as long as leaves it that distance.)
                const double R = 0.5 * (a1 + a) * std::cbrt((L.mass + me * M_EARTH) / (3.0 * totalStarMass));
                mostE = std::clamp(1.0 - (a1 * (1.0 + L.ecc) + need * R) / a, 0.0, 0.35);
                break;
            }
            if (a >= outer) break;
        }
        const bool giant = kind == 1, iceGiant = kind == 2;
        p.mass = me * M_EARTH;
        double teq = 278.6 * std::pow(std::max(totalLum, 1e-6), 0.25) / std::sqrt(a) * std::pow((1 - 0.3) / 0.7, 0.25);
        if (giant) {
            p.type = BodyType::GasGiant;
            double mj = p.mass / M_JUPITER;
            p.radius = R_JUPITER * (mj < 0.3 ? 0.75 + mj : 1.0) * std::pow(std::max(mj, 0.3), -0.04) * (teq > 1000 ? 1.25 : 1.0);
        } else if (iceGiant) {
            p.type = BodyType::IceGiant;
            p.radius = 3.9 * R_EARTH * std::pow(me / 15.0, 0.3);
        } else {
            p.radius = rockyRadius(me);
            p.type = classifyRocky(pr, me, teq, false, 0);
        }
        double e = std::min({pr.rayleigh(0.035), 0.35, mostE});
        double inc = pr.rayleigh(1.2 * PI / 180.0);
        // (Nor may it reach beyond what a second star leaves alone.)
        e = std::min(e, std::max(kept / a - 1.0, 0.0));
        double mu = muStar + units::G * p.mass;
        double n = std::sqrt(mu / (a * a * a * AU * AU * AU));
        const double lan = pr.uniform() * TAU, argp = pr.uniform() * TAU, M0 = pr.uniform() * TAU;
        stability::Step at{n, lan + argp + M0, lan + argp};
        if (step) {
            at = stability::inStep(steps.back(), step);
            n = at.n;
            a = stability::axisFor(mu, n) / AU;
            e = std::min(e, 0.02);
            inc *= 0.3;
            p.inStep = std::to_string(step + 1) + ":" + std::to_string(step) + " with " + sys->bodies[planetIdx.back()].name;
        }
        steps.push_back(at);
        dvec3 rr, vv;
        keplerToState(mu, a * AU, e, inc, lan, at.peri - lan, std::fmod(at.lambda - at.peri + n * t, TAU), rr, vv);
        p.pos = sysRot * rr;
        p.vel = sysRot * vv;
        if (!circumbinary) p.pos += sys->bodies[0].pos, p.vel += sys->bodies[0].vel; // (which itself goes round the centre it has in common with a second star)
        p.sma = a * AU;
        p.ecc = e;
        p.inc = inc;
        // Spin
        double tilt = pr.chance(0.1) ? pr.range(0.0, PI) : std::min(pr.rayleigh(0.3), 1.4);
        tilt *= smoothstepd(0.06, 0.4, a / std::cbrt(Ms)); // (tides set those close to the star upright)
        bool locked = a < 0.08 * std::sqrt(std::max(totalLum, 1e-3)) && !giant;
        dvec3 axis = sysRot * (glm::angleAxis(tilt, dvec3(1, 0, 0)) * glm::angleAxis(pr.uniform() * TAU, dvec3(0, 0, 1)) * dvec3(0, 0, 1));
        if (locked) axis = sysN;
        p.axisFrame = quatFromZ(axis);
        p.spinAxis = axis;
        p.rotPeriod = giant || iceGiant ? pr.range(9, 18) * 3600 : pr.logUniform(10, 50) * 3600;
        if (locked) {
            p.tidallyLocked = true;
            p.rotPeriod = TAU / n;
        }
        p.j2 = std::min((giant || iceGiant ? 0.13 : 0.31) * TAU * TAU * p.radius * p.radius * p.radius / (p.gm() * p.rotPeriod * p.rotPeriod), 0.02);
        p.rotPhase = pr.uniform() * TAU;
        p.albedo = giant ? 0.45 : (p.type == BodyType::Ice ? 0.7 : 0.25);
        p.name = s.name() + " " + std::string(1, (char)('b' + pIdx));
        configureBody(p, pr, teq);
        if ((giant || iceGiant) && pr.chance(giant ? 0.35 : 0.25)) {
            p.rings = true;
            p.ringInner = p.radius * pr.range(1.2, 1.5);
            p.ringOuter = p.radius * pr.range(1.9, 2.6);
            p.ringSeed = (uint32_t)pr.next();
            p.ringColor = iceGiant ? vec3(0.5f, 0.5f, 0.52f) : jitter(pr, vec3(0.85f, 0.78f, 0.66f), 0.1f);
        }
        planetIdx.push_back((int)sys->bodies.size());
        sys->bodies.push_back(p);
        pIdx++;
        double spacing = pr.range(1.45, 2.1);
        if (giant) spacing *= 1.25;
        a *= spacing;
    }

    // Moons
    for (int pi : planetIdx) {
        Body P = sys->bodies[pi];
        Rng mr(hashCombine(P.id, 0x30017));
        double me = P.mass / M_EARTH;
        bool giant = P.type == BodyType::GasGiant || P.type == BodyType::IceGiant;
        // Room for moons: as far out as they stay for good (with something to spare).
        const double room = 0.72 * stability::hill(P.sma, P.mass, totalStarMass) * stability::moon(P.ecc, 0.02, false);
        // A large moon inside the orbit that takes a planet's day would be dragged down by its tides.
        const double sameDay = std::cbrt(P.gm() * P.rotPeriod * P.rotPeriod / (TAU * TAU));
        int n = 0, bigOnes = 0;
        double am;
        bool line = false; // some of them in step, like Io, Europa and Ganymede
        std::vector<stability::Step> moonSteps;
        if (giant) {
            // Many small ones and one large one farther out, or a few large ones.
            const bool gas = P.type == BodyType::GasGiant;
            n = std::min((gas ? 4 : 3) + mr.poisson(gas ? 2.8 : 1.8), gas ? 10 : 8);
            bigOnes = gas ? mr.irange(1, 4) : mr.irange(0, 1);
            line = mr.chance(0.55);
            am = std::max(P.radius * mr.range(3.0, 4.6), P.rings ? P.ringOuter * 1.22 : 0.0);
        } else {
            n = me > 0.08 && mr.chance(me > 0.5 ? 0.88 : 0.62) ? (mr.chance(0.2) ? 2 : 1) : 0;
            const double lo = std::max(P.radius * 9.0, 1.25 * sameDay), hi = std::min(P.radius * 62.0, room);
            if (hi < lo * 1.02) n = 0;
            am = n ? mr.logUniform(lo, hi) : 0.0;
        }
        double teqP = 278.6 * std::pow(std::max(totalLum, 1e-6), 0.25) / std::sqrt(P.sma / AU);
        double lastMass = 0.0, lastA = 0.0;
        std::string lastName;
        // In the plane of the equator, or, farther out, in that of the planet's orbit.
        const double turnover = stability::laplace(P.j2 * P.radius * P.radius, P.sma, P.ecc, P.mass, totalStarMass);
        dvec3 star(0.0), starV(0.0);
        if (!circumbinary) star = sys->bodies[0].pos, starV = sys->bodies[0].vel;
        const dquat orbitFrame = quatFromZ(glm::normalize(glm::cross(P.pos - star, P.vel - starV)));
        dquat plane = P.axisFrame;
        // (Of a planet that lies on its side neither holds them where both pull alike: nothing stays there.)
        const double lean = std::acos(std::clamp(glm::dot(P.spinAxis, orbitFrame * dvec3(0, 0, 1)), -1.0, 1.0));
        const bool steep = lean > 0.5 && lean < PI - 0.5;
        auto nowhere = [&](double at) { return steep && at > 0.6 * turnover && at < 1.6 * turnover; };
        for (int k = 0; k < n; k++) {
            if (am > room) break;
            Body m;
            m.level = 2;
            m.parent = pi;
            m.id = hashCombine(P.id, 0x3003 + (uint64_t)k);
            Rng q(m.id);
            const bool great = giant && k >= n - bigOnes - (n > 5 ? 1 : 0) && (n <= 5 || k < n - 1);
            double frac = !giant ? q.logUniform(k ? 0.0004 : 0.002, k ? 0.003 : 0.02) : great ? q.logUniform(1.2e-5, 9e-5) : q.logUniform(6e-8, 3.5e-6);
            m.mass = P.mass * frac;
            // Clear of the one before it, or in step with it: two rounds to one, or three to two.
            int step = 0;
            if (k > 0) {
                if (line && !moonSteps.empty()) {
                    const int s2 = q.chance(0.72) ? 1 : 2;
                    if (stability::apart(lastA, 0.005, lastMass, lastA * std::pow((s2 + 1.0) / s2, 2.0 / 3.0), 0.005, m.mass, P.mass) > 6.0 && q.chance(0.7)) step = s2;
                }
                if (step && nowhere(lastA * std::pow((step + 1.0) / step, 2.0 / 3.0))) step = 0;
                while (!step && stability::apart(lastA, 0.01, lastMass, am, 0.01, m.mass, P.mass) < 11.0) am *= 1.02;
            }
            if (!step && nowhere(am)) am = 1.6 * turnover;
            if (!step && am > room) break;
            double mme = m.mass / M_EARTH;
            m.radius = mme < 0.01 ? R_EARTH * std::pow(mme, 0.3) * 1.1 : rockyRadius(mme);
            if (P.type == BodyType::IceGiant || teqP < 150) m.radius *= 1.15; // icy, less dense
            m.type = classifyRocky(q, mme, teqP, giant, am / P.radius);
            if (m.type == BodyType::Terrestrial || m.type == BodyType::Ocean) {
                if (mme < 0.08) m.type = BodyType::Barren;
            }
            double mu = P.gm() + m.gm();
            double e = std::min(q.rayleigh(giant ? 0.004 : 0.02), giant ? 0.01 : 0.06);
            double inc = q.rayleigh((giant ? 0.3 : 2.0) * PI / 180.0);
            double nmo = std::sqrt(mu / (am * am * am));
            const double lan = q.uniform() * TAU, argp = q.uniform() * TAU, M0 = q.uniform() * TAU;
            stability::Step at{nmo, lan + argp + M0, lan + argp};
            if (step) {
                at = stability::inStep(moonSteps.back(), step);
                nmo = at.n;
                am = stability::axisFor(mu, nmo);
                e = 0.004;
                inc *= 0.3;
                m.inStep = std::to_string(step + 1) + ":" + std::to_string(step) + " with " + lastName;
            }
            if (am > room) break;
            moonSteps.push_back(at);
            dvec3 rr, vv;
            keplerToState(mu, am, e, inc, lan, at.peri - lan, std::fmod(at.lambda - at.peri + nmo * t, TAU), rr, vv);
            if (!step) plane = am < turnover ? P.axisFrame : orbitFrame;
            m.pos = P.pos + plane * rr;
            m.vel = P.vel + plane * vv;
            m.sma = am;
            m.ecc = e;
            m.inc = inc;
            m.tidallyLocked = true;
            m.rotPeriod = TAU / nmo;
            m.axisFrame = plane;
            m.spinAxis = plane * dvec3(0, 0, 1);
            // Face the planet: body +X towards the parent at time t.
            dvec3 toP = glm::normalize(P.pos - m.pos);
            dvec3 lx = glm::inverse(m.axisFrame) * toP;
            m.rotPhase = std::atan2(lx.y, lx.x) - std::fmod(TAU * t / m.rotPeriod, TAU);
            m.albedo = m.type == BodyType::Ice ? 0.65 : 0.15;
            m.name = P.name + " " + romanNumeral(k + 1);
            configureBody(m, q, teqP);
            sys->bodies.push_back(m);
            lastMass = m.mass, lastA = am, lastName = m.name;
            am *= giant ? q.range(1.28, 1.75) : q.range(1.9, 2.8);
        }
    }

    // Remove net momentum so the system does not drift away from its origin.
    dvec3 p(0), c(0);
    double M = 0;
    for (auto& b : sys->bodies) {
        p += b.vel * b.mass;
        c += b.pos * b.mass;
        M += b.mass;
    }
    for (auto& b : sys->bodies) {
        b.vel -= p / M;
    }
    if (!super && small) addSmallBodies(*sys, SmallSetup{frost, totalLum, totalStarMass, circumbinary, sysRot, outer, !circumbinary && sepB > 0 ? kept : 1e9, t});
    sys->sortOut();
    sys->recomputeTimestep();
    return sys;
}

void StarSystem::sortOut() {
    stars_.clear(), heavy_.clear(), families_.clear();
    smallCount_ = 0;
    std::map<std::string, size_t> at;
    for (size_t i = 0; i < bodies.size(); i++) {
        const Body& b = bodies[i];
        if (!b.alive) continue;
        if (b.type == BodyType::Star) stars_.push_back((int)i);
        if (!b.small) {
            heavy_.push_back((int)i);
            continue;
        }
        smallCount_++;
        auto [it, fresh] = at.try_emplace(b.group, families_.size());
        if (fresh) families_.push_back({b.group, {}});
        families_[it->second].members.push_back((int)i);
    }
    for (Family& f : families_)
        std::stable_sort(f.members.begin(), f.members.end(), [&](int a, int b) { return bodies[a].radius > bodies[b].radius; });
}

int StarSystem::findById(uint64_t id) const {
    for (size_t i = 0; i < bodies.size(); i++)
        if (bodies[i].id == id && bodies[i].alive) return (int)i;
    return -1;
}

void StarSystem::recomputeTimestep() {
    minPeriod_ = 1e12;
    for (size_t i = 0; i < bodies.size(); i++) {
        const Body& b = bodies[i];
        if (!b.alive || b.small || (b.parent < 0 && i == 0)) continue;
        double M = b.parent >= 0 ? bodies[b.parent].mass : bodies[0].mass;
        double r = b.parent >= 0 ? glm::length(b.pos - bodies[b.parent].pos) : glm::length(b.pos - bodies[0].pos);
        double P = TAU * std::sqrt(r * r * r / (units::G * (M + b.mass)));
        minPeriod_ = std::min(minPeriod_, P);
    }
    dt_ = std::clamp(minPeriod_ / 120.0, 1.0, 86400.0 * 5);
}

void StarSystem::handleCollisions() {
    size_t n = bodies.size();
    for (size_t i = 0; i < n; i++) {
        if (!bodies[i].alive || bodies[i].small) continue;
        for (size_t j = i + 1; j < n; j++) {
            if (!bodies[j].alive || bodies[j].small) continue;
            double rr = bodies[i].radius + bodies[j].radius;
            if (glm::length2(bodies[j].pos - bodies[i].pos) < rr * rr) {
                size_t big = bodies[i].mass >= bodies[j].mass ? i : j, small = big == i ? j : i;
                Body& B = bodies[big];
                Body& S = bodies[small];
                double M = B.mass + S.mass;
                B.vel = (B.vel * B.mass + S.vel * S.mass) / M;
                B.pos = (B.pos * B.mass + S.pos * S.mass) / M;
                if (B.type != BodyType::Star)
                    B.radius = std::cbrt(B.radius * B.radius * B.radius + S.radius * S.radius * S.radius);
                B.mass = M;
                S.alive = false;
                // Orphans now orbit whatever absorbed their parent.
                for (auto& o : bodies)
                    if (o.parent == (int)small) o.parent = (int)big;
                collisions++;
                LOGI("collision: %s absorbed %s", B.name.c_str(), S.name.c_str());
            }
        }
    }
}

int StarSystem::dominantBody(const dvec3& p) const {
    int best = 0;
    int bestLevel = -1;
    double bestRatio = 1e300;
    for (size_t i = 0; i < bodies.size(); i++) {
        const Body& b = bodies[i];
        if (!b.alive) continue;
        double d = glm::length(p - b.pos);
        if (b.small && d > b.radius * 2e5) continue; // (out of its reach for sure)
        double soi;
        if (b.type == BodyType::Star) soi = 1e300;
        else {
            int par = b.parent >= 0 ? b.parent : 0;
            double D = glm::length(b.pos - bodies[par].pos);
            soi = D * std::cbrt(b.mass / (3.0 * bodies[par].mass));
            soi = std::max(soi, b.radius * 3.0);
        }
        if (d < soi && (b.level > bestLevel || (b.level == bestLevel && d / soi < bestRatio))) {
            best = (int)i;
            bestLevel = b.level;
            bestRatio = d / soi;
        }
    }
    return best;
}

double StarSystem::irradiance(const dvec3& p, dvec3* dir) const {
    double total = 0, best = 0;
    for (int i : stars_) {
        const Body& b = bodies[i];
        dvec3 d = b.pos - p;
        double r2 = std::max(glm::dot(d, d), b.radius * b.radius);
        double e = b.luminosity / (4.0 * PI * r2);
        total += e;
        if (e > best) {
            best = e;
            if (dir) *dir = glm::normalize(d);
        }
    }
    return total;
}

bool StarSystem::osculating(int i, double& a, double& e, dvec3& peri, dvec3& normal) const {
    const Body& b = bodies[i];
    int par = b.parent;
    dvec3 pp, pv;
    double M;
    if (par >= 0) {
        pp = bodies[par].pos;
        pv = bodies[par].vel;
        M = bodies[par].mass;
    } else {
        // Barycentre of the stars.
        pp = dvec3(0);
        pv = dvec3(0);
        M = 0;
        for (int k : stars_) {
            const Body& s = bodies[k];
            pp += s.pos * s.mass;
            pv += s.vel * s.mass;
            M += s.mass;
        }
        pp /= M;
        pv /= M;
    }
    dvec3 r = b.pos - pp, v = b.vel - pv;
    double mu = units::G * (M + b.mass);
    dvec3 h = glm::cross(r, v);
    double rl = glm::length(r);
    double energy = glm::dot(v, v) * 0.5 - mu / rl;
    if (energy >= 0) return false;
    a = -mu / (2.0 * energy);
    dvec3 ev = glm::cross(v, h) / mu - r / rl;
    e = glm::length(ev);
    normal = glm::normalize(h);
    peri = e > 1e-9 ? ev / e : r / rl;
    return e < 1.0;
}

int StarSystem::addBody(const Body& b) {
    bodies.push_back(b);
    sortOut();
    recomputeTimestep();
    return (int)bodies.size() - 1;
}
