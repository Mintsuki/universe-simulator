// Thunderstorms as things with a life of their own. The weather map says where
// they may be born; from then on each wells up as towering cumulus, flattens
// against the ceiling of the weather into an anvil, rains, flashes, and falls
// apart from below while its anvil drifts off and thins out. storm.comp draws
// them into a map around the camera, from which the shaders build the clouds.
#include "render/planet_renderer.h"
#include "core/log.h"
#include <algorithm>
#include <cmath>

using namespace units;

static constexpr double STORM_HALF = 170000.0; // half the width of the map (m)
static constexpr int STORM_N = 512;
static constexpr double STORM_CELL = 30000.0;  // one birth place for each square of this size (m) ...
static constexpr double STORM_SLOT = 2400.0;   // ... and span of time (s)

double PlanetRenderer::Storm::age(double t) const { return (t - birth) / life; }

dvec3 PlanetRenderer::Storm::at(double t, double radius) const { return glm::normalize(dir + drift * ((t - birth) / radius)); }

// What it looks like at a time.
PlanetRenderer::StormLook PlanetRenderer::Storm::look(double t) const {
    StormLook s;
    double a = age(t);
    if (a <= 0.0 || a >= 1.0) return s;
    double grow = smoothstepd(0.0, 0.3, a), spread = smoothstepd(0.26, 0.64, a), die = smoothstepd(0.6, 0.93, a);
    s.radius = radius * (0.45 + 0.55 * grow) * (1.0 - 0.8 * die) * (a > 0.93 ? smoothstepd(1.0, 0.93, a) : 1.0);
    // Pulses of the updraught push domes through the ceiling now and then.
    double pulse = std::exp(-std::pow((a - 0.44) / 0.14, 2.0)) * (0.6 + 0.4 * std::sin(t / 190.0 + seed * 20.0));
    s.top = top * (0.2 + 0.8 * std::pow(grow, 0.85)) + (anvil ? 0.045 * pulse : 0.0);
    if (anvil) {
        s.anvil = spread * (1.0 - smoothstepd(0.78, 1.0, a));
        s.anvilRadius = radius * (1.4 + 4.6 * spread + 1.6 * die);
        s.anvilOff = radius * (2.3 * spread + 1.8 * die);
    }
    s.rain = power * smoothstepd(0.24, 0.4, a) * (1.0 - smoothstepd(0.68, 0.88, a));
    return s;
}

const char* PlanetRenderer::Storm::stage(double t) const {
    double a = age(t);
    return a < 0.3 ? "growing" : a < 0.65 ? "mature" : "fading";
}

void PlanetRenderer::updateStorms(const StarSystem& sys, int index, const dvec3& camBody, double simTime, double now) {
    const Body& b = sys.bodies[index];
    PlanetGpu& pg = get(b);
    double alt = glm::length(camBody) - b.radius;
    bool on = pg.macro && pg.cloudsReady && alt < 250000.0 && b.radius > 3.0 * STORM_HALF && !b.atm.opaqueDeck &&
              (b.type == BodyType::Terrestrial || b.type == BodyType::Ocean || b.type == BodyType::Titan) && !getenv("NO_STORMS");
    if (!on) {
        storms_.clear();
        stormMapBody_ = 0;
        stormScan_ = -1e9;
        return;
    }
    const double R = b.radius, cellA = STORM_CELL / R;
    dvec3 n = glm::normalize(camBody);
    if (stormMapBody_ != b.id) {
        storms_.clear();
        stormScan_ = -1e9;
    }
    bool leap = std::abs(simTime - stormSim_) > 600.0;
    double before = stormSim_;
    stormSim_ = simTime;
    // Those that are over, or that were left behind.
    std::erase_if(storms_, [&](const Storm& s) {
        double a = s.age(simTime);
        return a <= -0.02 || a >= 1.0 || glm::length(s.at(simTime, R) - n) * R > STORM_HALF * 2.2;
    });
    // Births, looked for every couple of seconds in the weather of the squares around.
    if (now - stormScan_ > 2.0 || leap) {
        stormScan_ = now;
        struct Place { int64_t x, y; dvec3 dir; };
        std::vector<Place> places;
        std::vector<vec3> dirs;
        double lat = std::asin(std::clamp(n.z, -1.0, 1.0)), lon = std::atan2(n.y, n.x);
        int reach = (int)std::ceil(STORM_HALF * 1.15 / STORM_CELL);
        int64_t row0 = (int64_t)std::floor(lat / cellA);
        for (int64_t y = row0 - reach; y <= row0 + reach; y++) {
            double la = (y + 0.5) * cellA;
            if (std::abs(la) > 1.5) continue;
            double w = cellA / std::cos(la);
            int64_t col0 = (int64_t)std::floor(lon / w);
            for (int64_t x = col0 - reach; x <= col0 + reach; x++) {
                double lo = (x + 0.5) * w;
                dvec3 d(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
                if (glm::length(d - n) * R > STORM_HALF * 1.2) continue;
                places.push_back({x, y, d});
                dirs.push_back(vec3(d));
            }
        }
        std::vector<vec4> w;
        if (!dirs.empty() && probeWeather(b, dirs, w, nullptr, nullptr, true))
            for (size_t k = 0; k < places.size(); k++) {
                const Place& p = places[k];
                // How ripe the air is for them: thunder on the map, or tall cumulus.
                double ripe = std::max((double)smoothstepd(0.05, 0.55, w[k].w), 0.55 * smoothstepd(0.62, 0.86, w[k].y) * smoothstepd(0.25, 0.6, w[k].x));
                if (ripe < 0.03) continue;
                int64_t slot0 = (int64_t)std::floor(simTime / STORM_SLOT);
                for (int64_t slot = slot0 - 3; slot <= slot0; slot++) {
                    auto h = [&](int q) { return weather::chance01(b.surf.seed ^ 0x57042u, p.x, p.y, slot, q); };
                    if (h(0) > 0.75 * ripe) continue;
                    Storm s;
                    s.birth = (slot + h(1)) * STORM_SLOT;
                    s.power = std::clamp(ripe * (0.55 + 0.65 * h(2)), 0.0, 1.0);
                    s.life = 60.0 * (45.0 + 35.0 * h(3) + 30.0 * s.power);
                    double a = s.age(simTime);
                    if (a <= 0.0 || a >= 0.97) continue;
                    bool known = false;
                    for (const Storm& o : storms_) known |= o.x == p.x && o.y == p.y && o.slot == slot;
                    if (known) continue;
                    // One that would already be old was not there a moment ago: unless we have
                    // only just arrived, wait for the next.
                    if (!leap && stormMapBody_ == b.id && glm::length(p.dir - stormSeen_) * R < STORM_HALF && a > 0.12) continue;
                    s.x = p.x;
                    s.y = p.y;
                    s.slot = slot;
                    s.seed = h(4);
                    dvec3 e1 = glm::normalize(glm::cross(std::abs(p.dir.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), p.dir)), e2 = glm::cross(p.dir, e1);
                    s.drift = weather::wind(b, p.dir, s.birth, 1.0);
                    s.dir = glm::normalize(p.dir + (e1 * (h(5) - 0.5) + e2 * (h(6) - 0.5)) * (cellA * 0.9) - s.drift * (s.life * 0.45 / R));
                    s.anvil = s.power > 0.4;
                    s.radius = s.anvil ? 2300.0 + 2700.0 * s.power * (0.6 + 0.6 * h(7)) : 1300.0 + 1300.0 * h(7);
                    s.top = s.anvil ? 0.78 + 0.15 * s.power : 0.36 + 0.2 * h(8);
                    storms_.push_back(s);
                }
            }
        stormSeen_ = n;
    }
    (void)before;
    // One set down for testing, and the storm any tornado hangs from.
    std::vector<Storm> all = storms_;
    if (forcedStorm_.life > 0.0) all.push_back(forcedStorm_);
    for (const Twister& t : twisters_)
        if (t.kind == weather::Vortex::Tornado) {
            Storm s;
            s.life = 6000.0;
            s.birth = simTime - 0.5 * s.life;
            s.power = 1.0;
            s.radius = 5200.0;
            s.top = 0.93;
            s.seed = 0.37;
            // (It stands under the trailing edge.)
            dvec3 go = weather::wind(b, t.dirB, simTime, 1.0);
            go = glm::length(go) > 0.5 ? glm::normalize(go) : glm::normalize(glm::cross(dvec3(0, 0, 1), t.dirB));
            s.dir = glm::normalize(t.dirB + go * (2900.0 / R));
            all.push_back(s);
        }
    // One that stands there all of a sudden: new clouds, and nothing to remember of the old.
    const int sudden = (int)(all.size() - storms_.size());
    if (sudden > stormsSudden_) {
        cloudPrev_ = CloudHistory();
        fieldBody_ = 0;
    }
    stormsSudden_ = sudden;
    std::sort(all.begin(), all.end(), [&](const Storm& p, const Storm& q) { return glm::length2(p.at(simTime, R) - n) < glm::length2(q.at(simTime, R) - n); });
    if (all.size() > 40) all.resize(40);
    stormsNow_ = all;
    // The map.
    if (!stormTex_.id) {
        stormTex_.create2D(STORM_N, STORM_N, GL_RGBA16F);
        stormTex_.filter(GL_LINEAR, GL_LINEAR);
        stormTex_.wrap(GL_CLAMP_TO_EDGE);
    }
    stormMapBody_ = b.id;
    stormN_ = n;
    stormE1_ = glm::normalize(glm::cross(std::abs(n.z) < 0.95 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), n));
    stormE2_ = glm::cross(n, stormE1_);
    stormHalf_ = STORM_HALF / R;
    dvec3 up = weather::wind(b, n, simTime, 1.0);
    vec2 along((float)glm::dot(up, stormE1_), (float)glm::dot(up, stormE2_));
    along = glm::length(along) > 0.3f ? glm::normalize(along) : vec2(1.0f, 0.0f);
    stormAlong_ = glm::normalize(stormE1_ * (double)along.x + stormE2_ * (double)along.y);
    vec4 A[40], B[40], C[40];
    int count = 0;
    for (const Storm& s : all) {
        StormLook k = s.look(simTime);
        if (k.radius < 100.0 && k.anvil <= 0.0) continue;
        dvec3 d = s.at(simTime, R);
        double c = glm::dot(d, n);
        if (c < 0.5) continue;
        vec2 p((float)(glm::dot(d, stormE1_) / c * R), (float)(glm::dot(d, stormE2_) / c * R));
        A[count] = vec4(p, (float)std::max(k.radius, 1.0), (float)std::min(k.top, 0.99));
        B[count] = vec4(p + along * (float)k.anvilOff, (float)std::max(k.anvilRadius, 1.0), (float)k.anvil);
        C[count++] = vec4((float)k.rain, (float)s.seed, (float)(std::fmod(simTime - s.birth, 1e6) / 700.0), (float)s.power);
    }
    stormMap_.use();
    stormMap_.set("uSize", STORM_N);
    stormMap_.set("uHalfM", (float)STORM_HALF);
    stormMap_.set("uCells", count);
    stormMap_.set("uAlong", along);
    if (count) {
        stormMap_.setArr("uCellA", A, count);
        stormMap_.setArr("uCellB", B, count);
        stormMap_.setArr("uCellC", C, count);
    }
    glBindImageTexture(0, stormTex_.id, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    glDispatchCompute(STORM_N / 8, STORM_N / 8, 1);
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void PlanetRenderer::setStormUniforms(Shader& s, uint64_t body, int unit) {
    bool on = stormMapBody_ != 0 && stormMapBody_ == body && stormTex_.id;
    s.set("uStormOn", on ? 1 : 0);
    s.set("uStorm", unit);
    if (!on) return;
    stormTex_.bind(unit);
    s.set("uStormN", vec3(stormN_));
    s.set("uStormE1", vec3(stormE1_));
    s.set("uStormE2", vec3(stormE2_));
    s.set("uStormHalf", (float)stormHalf_);
    s.set("uStormAlong", vec3(stormAlong_));
}

// The weather maps on either side of now, and how far it is between them.
void PlanetRenderer::setWeatherUniforms(Shader& s, const PlanetGpu& pg, int unit, int unitNext, double t) {
    s.set("uWeather", unit);
    pg.cloudTex().bind(unit);
    s.set("uWeatherNext", unitNext);
    float mix = pg.cloudMix(t);
    s.set("uWeatherMix", mix);
    pg.clouds[mix > 0.0f ? pg.cloudNext : pg.cloudFront].bind(unitNext);
}

void PlanetRenderer::setNextMap(Shader& s, const char* name, const PlanetGpu& pg, bool high, int unit, double t) {
    float mix = pg.cloudMix(t);
    s.set("uWeatherMix", mix);
    s.set(name, unit);
    int k = mix > 0.0f ? pg.cloudNext : pg.cloudFront;
    (high ? pg.high : pg.clouds)[k].bind(unit);
}

void PlanetRenderer::forceStorm(const Body& b, const dvec3& dirB, double simTime, double age, double power) {
    Storm s;
    s.power = std::clamp(power, 0.1, 1.0);
    s.life = 60.0 * (75.0 + 30.0 * s.power);
    s.birth = simTime - age * s.life;
    s.drift = weather::wind(b, dirB, simTime, 1.0);
    // (Where asked when it is halfway through its life.)
    s.dir = glm::normalize(dirB - s.drift * (s.life * 0.5 / b.radius));
    s.seed = 0.61;
    s.anvil = s.power > 0.4;
    s.radius = s.anvil ? 2300.0 + 2700.0 * s.power : 1900.0;
    s.top = s.anvil ? 0.78 + 0.15 * s.power : 0.45;
    forcedStorm_ = s;
    stormsSudden_ = 0;
}
