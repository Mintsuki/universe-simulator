// What land, water and the seasons do to the weather: feeds the air mass model of
// the shaders (airmass.glsl, orography.comp) and bends the wind near the ground.
#include "render/planet_renderer.h"
#include "core/jobs.h"
#include "core/log.h"
#include <algorithm>
#include <cmath>

using namespace units;

void PlanetRenderer::updateSeason(PlanetGpu& pg, const StarSystem& sys, int index, double simTime) {
    if (!pg.macro || std::abs(simTime - pg.seasonTime) < 7200.0) return;
    pg.seasonTime = simTime;
    pg.season = weather::season(sys, index);
    weather::setSurface(sys.bodies[index].id, pg.macro, pg.season);
}

void PlanetRenderer::setSeasonUniforms(Shader& s, const PlanetGpu& pg) {
    glUniform4fv(s.loc("uSeason"), weather::SEASON_N, &pg.season.t[0].x);
}

void PlanetRenderer::setAirUniforms(Shader& s, const PlanetGpu& pg, const Body& b, double t) {
    double ea, eb, wa, fa, fb;
    weather::epochs(t, ea, eb, wa, fa, fb);
    weather::Cyclone cs[2][weather::CYCLONES];
    weather::cyclones(b, ea, t, cs[0]);
    weather::cyclones(b, eb, t, cs[1]);
    vec4 cyc[14];
    float twist[14];
    vec2 power[14];
    for (int k = 0; k < 14; k++) {
        const weather::Cyclone& c = cs[k / 7][k % 7];
        cyc[k] = vec4(c.center, c.radius);
        twist[k] = c.twist;
        power[k] = vec2(c.vmax, c.strength);
    }
    glUniform4fv(s.loc("uCyc"), 14, &cyc[0].x);
    glUniform1fv(s.loc("uCycTwist"), 14, twist);
    glUniform2fv(s.loc("uCycV"), 14, &power[0].x);
    s.set("uWind", b.atm.windSpeed);
    s.set("uFa", (float)fa);
    s.set("uFb", (float)fb);
    s.set("uWa", (float)wa);
    {
        weather::DustStorm ds[weather::DUST_STORMS];
        vec4 at[weather::DUST_STORMS];
        float amount[weather::DUST_STORMS] = {};
        if (b.type == BodyType::Desert) weather::dustStorms(b, t, ds);
        for (int k = 0; k < weather::DUST_STORMS; k++) at[k] = vec4(ds[k].center, ds[k].radius), amount[k] = ds[k].amount;
        glUniform4fv(s.loc("uDustAt"), weather::DUST_STORMS, &at[0].x);
        glUniform1fv(s.loc("uDustPower"), weather::DUST_STORMS, amount);
    }
    // The land and water under it.
    bool land = pg.uploaded && pg.reliefCube.id && !getenv("NO_OROGRAPHY");
    s.set("uHasRelief", land ? 1 : 0);
    s.set("uRelief", 1);
    s.set("uSea", 2);
    if (!land) return;
    pg.reliefCube.bind(1);
    pg.seaCube.bind(2);
    s.set("uR", (float)b.radius);
    s.set("uFreeze", b.surf.liquid == 1 ? -1.8f : -1e6f);
    // Three hours of a day of twenty-four after noon.
    double a = (b.rotPeriod >= 0 ? 1.0 : -1.0) * PI / 4.0;
    const dvec3& sun = pg.sunB;
    s.set("uSunLagB", vec3((float)(sun.x * std::cos(a) - sun.y * std::sin(a)), (float)(sun.x * std::sin(a) + sun.y * std::cos(a)), (float)sun.z));
    s.set("uDiurnal", (float)diurnalSwing(b));
    setSeasonUniforms(s, pg);
}

double PlanetRenderer::diurnalSwing(const Body& b) {
    if (b.atm.opaqueDeck) return 0.0;
    double day = std::abs(b.rotPeriod) / 86400.0;
    double thin = b.atm.pressure < 0.3 ? 2.6 : 1.0 / std::sqrt(std::max((double)b.atm.pressure, 0.6));
    return 13.0 * thin * std::clamp(std::sqrt(day), 0.3, 1.8) * std::clamp(b.temperature / 288.0, 0.2, 1.6);
}

// Half the width of the map of the land around the camera (m), and its texels.
static constexpr double PATCH_HALF = 128000.0;
static constexpr int PATCH_N = 256;

// Before updateOrography(). b: the world whose air the camera is close to, or none.
void PlanetRenderer::fadeOrography(const Body* b, const dvec3& camBody, double now) {
    const double dt = std::clamp(now - oroClock_, 0.0, 0.1);
    oroClock_ = now;
    if (!b) {
        oroNear_ = 0;
        if (oroBody_ && (oroFade_ -= dt / 3.0) <= 0.0) oroBody_ = 0;
        return;
    }
    // (Whoever comes down here was seen higher up before.)
    const double alt = glm::length(camBody) - b->radius, from = b->atm.cloudHeight + b->atm.cloudThickness + 10000.0;
    if (oroNear_ != b->id ? alt < 0.8 * from : glm::length(camBody - oroCam_) > 20000.0) oroJump_ = now;
    oroNear_ = b->id;
    oroCam_ = camBody;
    if (oroBody_ == b->id) oroFade_ = std::min(oroFade_ + dt / 6.0, 1.0);
}

void PlanetRenderer::updateOrography(const StarSystem& sys, int index, const dvec3& camBody, double simTime) {
    const Body& b = sys.bodies[index];
    PlanetGpu& pg = get(b);
    double alt = glm::length(camBody) - b.radius;
    bool on = pg.macro && pg.cloudsReady && alt < 80000.0 && b.radius > 4.0 * PATCH_HALF && localWx_.body == b.id && !getenv("NO_OROGRAPHY");
    if (!on) {
        oroBody_ = 0;
        return;
    }
    dvec3 n = glm::normalize(camBody);
    if (reliefJob_ && reliefJob_->done) {
        if (reliefJob_->body == b.id) relief_ = reliefJob_;
        reliefJob_.reset();
        if (relief_ && relief_->body == b.id) {
            if (!reliefTex_.id) {
                reliefTex_.create2D(PATCH_N, PATCH_N, GL_RG32F, 9);
                reliefTex_.wrap(GL_CLAMP_TO_EDGE);
                oroTex_.create2D(PATCH_N, PATCH_N, GL_RGBA16F);
                oroTex_.filter(GL_LINEAR, GL_LINEAR);
                oroTex_.wrap(GL_CLAMP_TO_EDGE);
            }
            reliefTex_.filter(GL_LINEAR_MIPMAP_LINEAR, GL_LINEAR);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, PATCH_N, PATCH_N, GL_RG, GL_FLOAT, relief_->h.data());
            glGenerateMipmap(GL_TEXTURE_2D);
            oroFrame_ = 0;
        }
    }
    bool have = relief_ && relief_->body == b.id;
    double off = have ? std::acos(std::clamp(glm::dot(relief_->n, n), -1.0, 1.0)) * b.radius : 1e30;
    if (off > 0.35 * PATCH_HALF && !reliefJob_) {
        auto job = std::make_shared<ReliefPatch>();
        job->body = b.id;
        job->n = n;
        job->e1 = glm::normalize(glm::cross(std::abs(n.z) < 0.95 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), n)); // east
        job->e2 = glm::cross(n, job->e1);                                                               // north
        job->half = PATCH_HALF / b.radius;
        reliefJob_ = job;
        std::shared_ptr<PlanetMacro> m = pg.macro;
        JobSystem::get().submit([job, m]() {
            job->h.resize((size_t)PATCH_N * PATCH_N);
            int k = std::min(m->kMacro + 4, (int)sh::NOCT); // relief down to a couple of km
            JobSystem::get().parallelFor(PATCH_N, [&](int y) {
                for (int x = 0; x < PATCH_N; x++) {
                    dvec2 q(((x + 0.5) / PATCH_N * 2.0 - 1.0) * job->half, ((y + 0.5) / PATCH_N * 2.0 - 1.0) * job->half);
                    double w, h = m->height(glm::normalize(job->n + job->e1 * q.x + job->e2 * q.y), &w, 0.0f, k, false);
                    job->h[(size_t)y * PATCH_N + x] = vec2((float)std::max(h, w), w > h ? 1.0f : 0.0f);
                }
            });
            job->lo = 1e9f;
            job->hi = -1e9f;
            for (const vec2& v : job->h) job->lo = std::min(job->lo, v.x), job->hi = std::max(job->hi, v.x);
            job->done = true;
        });
    }
    if (off > 2.0 * PATCH_HALF) { // left behind
        oroBody_ = 0;
        return;
    }
    if (oroBody_ != b.id) {
        oroFade_ = oroClock_ - oroJump_ < 10.0 ? 1.0 : 0.0;
        if (oroFade_ > 0.0) cloudPrev_ = CloudHistory(), events |= 512; // (it is all there at once, with its fog)
    }
    oroBody_ = b.id;
    if (oroFrame_ && frame_ - oroFrame_ < 8 && std::abs(simTime - oroTime_) < 120.0) return;
    oroFrame_ = frame_;
    events |= 128;
    oroTime_ = simTime;
    // Fog: thick at the end of a clear, calm, damp night, burnt off within a few
    // hours of sunrise.
    const LocalWeather& wx = localWx_;
    double e = glm::dot(n, pg.sunB), turn = -2.0 * PI * 600.0 / b.rotPeriod;
    dvec3 later(pg.sunB.x * std::cos(turn) - pg.sunB.y * std::sin(turn), pg.sunB.x * std::sin(turn) + pg.sunB.y * std::cos(turn), pg.sunB.z);
    bool morning = glm::dot(n, later) > e;
    double night = morning ? 1.0 - smoothstepd(0.1, 0.36, e) : smoothstepd(-0.1, -0.55, e);
    bool water = b.surf.liquid == 1 && (b.type == BodyType::Terrestrial || b.type == BodyType::Ocean);
    // (Without the gusts at the camera: they would make the fog of the whole country pulse.)
    double wind = glm::length(wx.windMeanB);
    double calm = 1.0 - smoothstepd(3.0, 7.5, wind);
    double land = !water ? 0.0 : night * calm * smoothstepd(0.62, 0.86, wx.humidity) * (1.0 - 0.6 * wx.w.x) * (1.0 - 0.7 * std::min(wx.w.z * 2.0f, 1.0f));
    double sea = !water ? 0.0 : smoothstepd(0.35, 1.7, wx.chill) * smoothstepd(0.78, 0.95, wx.humidity);
    // Sea smoke: vapour off water much warmer than still, cold air.
    if (water) sea = std::max(sea, 0.45 * smoothstepd(1.6, 3.5, wx.heat) * calm);
    if (const char* f = getenv("FORCE_FOG")) land = atof(f); // testing
    fogLand_ = (float)land;
    fogSea_ = (float)sea;
    // Shores breathe with the sun.
    double a = PI / 4.0;
    dvec3 lag(pg.sunB.x * std::cos(a) - pg.sunB.y * std::sin(a), pg.sunB.x * std::sin(a) + pg.sunB.y * std::cos(a), pg.sunB.z);
    double warm = smoothstepd(2.0, 18.0, wx.airC), sunny = glm::dot(n, lag);
    double breeze = warm * (sunny > 0.0 ? smoothstepd(0.25, 0.8, sunny) : -0.6 * smoothstepd(0.1, 0.6, -sunny)) * (1.0 - smoothstepd(8.0, 18.0, wind));
    dvec3 w = weather::wind(b, n, simTime, 1.0);
    vec2 dir((float)glm::dot(w, relief_->e1), (float)glm::dot(w, relief_->e2));
    float U = glm::length(dir);
    oro_.use();
    oro_.set("uMap", 1);
    reliefTex_.bind(1);
    oro_.set("uElevCube", 10);
    pg.elevCube.bind(10);
    oro_.set("uSize", PATCH_N);
    oro_.set("uHalfM", (float)PATCH_HALF);
    oro_.set("uHalf", (float)relief_->half);
    oro_.set("uN", vec3(relief_->n));
    oro_.set("uE1", vec3(relief_->e1));
    oro_.set("uE2", vec3(relief_->e2));
    oro_.set("uDir", U > 0.1f ? dir / U : vec2(1.0f, 0.0f));
    oro_.set("uU", U);
    oro_.set("uBaseMin", b.atm.cloudHeight);
    oro_.set("uHumid", (float)wx.humidity);
    oro_.set("uBreeze", (float)breeze);
    oroHeat_ = (float)std::max(breeze, 0.0);
    oro_.set("uFogLand", fogLand_);
    oro_.set("uFogSea", fogSea_);
    glBindImageTexture(0, oroTex_.id, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    glDispatchCompute(PATCH_N / 8, PATCH_N / 8, 1);
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void PlanetRenderer::setOroUniforms(Shader& s, uint64_t body, int unit) {
    bool on = oroBody_ != 0 && oroBody_ == body && relief_ && oroTex_.id;
    s.set("uOroOn", on ? 1 : 0);
    s.set("uOro", unit);
    if (!on) return;
    oroTex_.bind(unit);
    s.set("uOroN", vec3(relief_->n));
    s.set("uOroE1", vec3(relief_->e1));
    s.set("uOroE2", vec3(relief_->e2));
    s.set("uOroHalf", (float)relief_->half);
    s.set("uOroHeat", oroHeat_);
    s.set("uOroFade", (float)smoothstepd(0.0, 1.0, oroFade_));
}

// The wind near the ground: faster over crests, slack in valleys and turned along
// them; up the slopes by day and down them by night. above: height over the
// ground (m).
dvec3 PlanetRenderer::localWind(const Body& b, const dvec3& dirB, double t, double above) const {
    dvec3 w = weather::wind(b, dirB, t, 0.2 + 0.8 * smoothstepd(50.0, 1500.0, above));
    if (!relief_ || relief_->body != b.id || oroBody_ != b.id) return w;
    const ReliefPatch& p = *relief_;
    double c = glm::dot(dirB, p.n);
    dvec2 q(glm::dot(dirB, p.e1) / (c * p.half), glm::dot(dirB, p.e2) / (c * p.half));
    if (c < 0.5 || std::max(std::abs(q.x), std::abs(q.y)) > 0.9) return w;
    auto at = [&](double dx, double dy) { // m from here
        double x = std::clamp((q.x + dx / PATCH_HALF) * 0.5 + 0.5, 0.0, 1.0) * PATCH_N - 0.5, y = std::clamp((q.y + dy / PATCH_HALF) * 0.5 + 0.5, 0.0, 1.0) * PATCH_N - 0.5;
        int xi = std::clamp((int)x, 0, PATCH_N - 2), yi = std::clamp((int)y, 0, PATCH_N - 2);
        float fx = (float)std::clamp(x - xi, 0.0, 1.0), fy = (float)std::clamp(y - yi, 0.0, 1.0);
        size_t i = (size_t)yi * PATCH_N + xi;
        return (double)glm::mix(glm::mix(p.h[i].x, p.h[i + 1].x, fx), glm::mix(p.h[i + PATCH_N].x, p.h[i + PATCH_N + 1].x, fx), fy);
    };
    double here = at(0, 0), ring = 0;
    for (int k = 0; k < 8; k++) ring += at(6000.0 * std::cos(k * PI / 4.0), 6000.0 * std::sin(k * PI / 4.0)) / 8.0;
    dvec2 slope((at(2000, 0) - at(-2000, 0)) / 4000.0, (at(0, 2000) - at(0, -2000)) / 4000.0);
    double near = 1.0 - smoothstepd(300.0, 1800.0, above);
    double crest = smoothstepd(40.0, 500.0, here - ring), valley = smoothstepd(40.0, 450.0, ring - here);
    double g = glm::length(slope);
    dvec3 up = g > 1e-6 ? glm::normalize(p.e1 * slope.x + p.e2 * slope.y - dirB * glm::dot(p.e1 * slope.x + p.e2 * slope.y, dirB)) : dvec3(0.0);
    // Along the valley, not across it.
    w -= up * (glm::dot(w, up) * near * std::min(g / 0.12, 1.0) * (0.25 + 0.55 * valley));
    w *= 1.0 + near * (0.75 * crest - 0.4 * valley);
    // Breezes on slopes and shores, felt when little else blows.
    double sun = glm::dot(dirB, planets_.at(b.id)->sunB);
    double heat = sun > 0.0 ? sun : std::max(-0.6, 2.0 * sun);
    w += up * (std::min(g * 25.0, 4.0) * heat * near * (b.atm.pressure > 0.05 ? 1.0 : 0.0));
    return w;
}
