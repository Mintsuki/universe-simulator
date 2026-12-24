#include "render/giant_renderer.h"
#include "render/planet_renderer.h"
#include "render/system_renderer.h"
#include "core/log.h"
#include "core/rng.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/type_ptr.hpp>

using namespace units;

static constexpr double HALF[3] = {420.0, 3200.0, 15000.0}; // of the squares, for Jupiter (km)

bool GiantRenderer::init() {
    bool ok = map_.loadCompute("giant/map.comp");
    ok &= sky_.loadGraphics("post/fullscreen.vert", "giant/sky.frag");
    ok &= resolve_.loadGraphics("post/fullscreen.vert", "planet/cloud_resolve.frag");
    ok &= show_.loadGraphics("post/fullscreen.vert", "giant/show.frag");
    return ok;
}

void GiantRenderer::reload() {
    for (Shader* s : {&map_, &sky_, &resolve_, &show_}) s->reload();
    for (Square& q : squares_) q.valid = false;
}

void GiantRenderer::setClouds(Renderer& r, Shader& s, const Body& b, double simT, double sunZ) {
    s.setArr("uBand", b.surf.bandColors, 4);
    s.set("uBandCount", b.surf.bandCount);
    s.set("uTurb", b.surf.turbulence);
    s.set("uSeed", (float)(b.surf.seed % 1000) * 0.0137f);
    s.set("uIceGiant", b.type == BodyType::IceGiant ? 1 : 0);
    s.set("uSunZ", (float)sunZ);
    // Flow maps in two phases (bounded shear, re-forming each epoch), worked out here in double precision.
    const double P = 5.0e5, ICE = 1.1e5; // (clouds of ice last a day or two)
    double x = simT / P;
    s.set("uPhase0", (float)((x - std::floor(x)) * P));
    s.set("uPhase1", (float)((x + 0.5 - std::floor(x + 0.5)) * P));
    s.set("uEpoch0", (float)std::fmod(std::floor(x), 97.0));
    s.set("uEpoch1", (float)std::fmod(std::floor(x + 0.5) + 0.5, 97.0));
    s.set("uPhaseW", (float)(1.0 - std::abs((x - std::floor(x)) * 2.0 - 1.0)));
    x = simT / ICE;
    s.set("uIce0", (float)((x - std::floor(x)) * ICE));
    s.set("uIce1", (float)((x + 0.5 - std::floor(x + 0.5)) * ICE));
    s.set("uIceEpoch0", (float)std::fmod(std::floor(x), 97.0) * 1.7f);
    s.set("uIceEpoch1", (float)std::fmod(std::floor(x + 0.5) + 0.5, 97.0) * 1.7f);
    s.set("uIceW", (float)(1.0 - std::abs((x - std::floor(x)) * 2.0 - 1.0)));
    // What lives in them.
    const giants::Weather w = giants::weather(b, simT);
    vec4 A[giants::VORTICES], B[giants::VORTICES], plumes[giants::PLUMES], C[2 * giants::CYCLONES];
    vec2 Q[giants::PLUMES];
    int n = 0;
    for (const giants::Vortex& o : w.vortex) {
        if (o.strength <= 0.0f || o.radius <= 0.0f) continue;
        A[n] = vec4((float)(std::cos(o.lat) * std::cos(o.lon)), (float)(std::cos(o.lat) * std::sin(o.lon)), (float)std::sin(o.lat), o.radius);
        B[n++] = vec4(o.strength, o.red, o.squash, o.spin);
    }
    s.set("uVortices", n);
    if (n) s.setArr("uVortexA", A, n), s.setArr("uVortexB", B, n);
    for (int k = 0; k < giants::PLUMES; k++) {
        plumes[k] = vec4((float)w.plume[k].lat, (float)std::remainder(w.plume[k].lon, 2.0 * PI), w.plume[k].wake, w.plume[k].width);
        Q[k] = vec2(w.plume[k].strength, w.plume[k].fresh);
    }
    s.setArr("uPlumeA", plumes, giants::PLUMES);
    glUniform2fv(s.loc("uPlumeB"), giants::PLUMES, &Q[0].x);
    for (int k = 0; k < 2 * giants::CYCLONES; k++) C[k] = w.cyclone[k / giants::CYCLONES][k % giants::CYCLONES];
    s.setArr("uCyclone", C, 2 * giants::CYCLONES);
    const int count[2] = {w.cyclones[0], w.cyclones[1]}, hexagon[2] = {w.hexagon[0], w.hexagon[1]};
    glUniform1iv(s.loc("uCyclones"), 2, count);
    glUniform1iv(s.loc("uHexagon"), 2, hexagon);
    glUniform1fv(s.loc("uHexTurn"), 2, w.hexTurn);
    s.set("uMurkTurn", w.murkTurn);
    s.set("uYears", w.belts);
    s.set("uDays", (float)std::fmod(simT / 86400.0, 4096.0));
    s.set("uSlope3D", 6);
    r.slope3D().bind(6);
    s.set("uNoise3D", 5);
    r.noise3DMip().bind(5);
}

void GiantRenderer::targets(int w, int h) {
    if (w == w_ && h == h_) return;
    w_ = w;
    h_ = h;
    auto make = [](Texture& t, int tw, int th, GLenum fmt, GLenum filter) {
        t.create2D(tw, th, fmt);
        t.filter(filter, filter);
        t.wrap(GL_CLAMP_TO_EDGE);
    };
    make(rawCol_, (w + 1) / 2, (h + 1) / 2, GL_RGBA16F, GL_LINEAR);
    make(rawDist_, (w + 1) / 2, (h + 1) / 2, GL_R32F, GL_NEAREST);
    make(rawGlow_, (w + 1) / 2, (h + 1) / 2, GL_RGBA16F, GL_LINEAR);
    rawFbo_.create();
    rawFbo_.attach(GL_COLOR_ATTACHMENT0, rawCol_);
    rawFbo_.attach(GL_COLOR_ATTACHMENT1, rawDist_);
    rawFbo_.attach(GL_COLOR_ATTACHMENT2, rawGlow_);
    const GLenum bufs[3] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
    glDrawBuffers(3, bufs);
    rawFbo_.complete();
    for (int k = 0; k < 2; k++) {
        make(col_[k], w, h, GL_RGBA16F, GL_LINEAR);
        make(info_[k], w, h, GL_RGBA16F, GL_NEAREST);
        fbo_[k].create();
        fbo_[k].attach(GL_COLOR_ATTACHMENT0, col_[k]);
        fbo_[k].attach(GL_COLOR_ATTACHMENT1, info_[k]);
        glDrawBuffers(2, bufs);
        fbo_[k].complete();
    }
    prev_.body = 0;
}

void GiantRenderer::setMaps(Shader& s, double cell) {
    vec3 n[LEVELS], e1[LEVELS], e2[LEVELS];
    for (int k = 0; k < LEVELS; k++) n[k] = vec3(squares_[k].n), e1[k] = vec3(squares_[k].e1), e2[k] = vec3(squares_[k].e2);
    s.setArr("uMapN", n, LEVELS);
    s.setArr("uMapE1", e1, LEVELS);
    s.setArr("uMapE2", e2, LEVELS);
    s.set("uMapHalf", vec3((float)(HALF[0] * cell), (float)(HALF[1] * cell), (float)(HALF[2] * cell)));
}

void GiantRenderer::updateMaps(Renderer& r, const Body& b, const dvec3& camB, const dvec3& sunB, double simTime, double passed, bool leap) {
    if (!mapA_.id) {
        for (Texture* t : {&mapA_, &mapB_}) {
            t->create2DArray(MAP_N, MAP_N, LEVELS, GL_RGBA16F);
            t->filter(GL_LINEAR, GL_LINEAR);
            t->wrap(GL_CLAMP_TO_EDGE);
        }
    }
    const double cell = giants::cloudUnit(b) / 27000.0;
    const dvec3 n = glm::normalize(camB);
    // (The squares go with the wind, so that what they show hardly moves in them.)
    const dquat wind = glm::angleAxis(giants::jet(b, std::asin(std::clamp(n.z, -1.0, 1.0))) * passed, dvec3(0, 0, 1));
    for (Square& q : squares_) q.n = wind * q.n, q.e1 = wind * q.e1, q.e2 = wind * q.e2;
    // (When time runs so fast that every frame is a leap, a leap is no reason to do it all.)
    leaps_ = leap ? leaps_ + 1 : 0;
    if (leaps_ > 2) leap = false;
    giants::cells(b, simTime, n, 5200000.0 * cell, cells_);
    if (cells_.size() > 40) cells_.resize(40);
    vec4 A[40], B[40];
    for (size_t i = 0; i < cells_.size(); i++) {
        const giants::Cell& c = cells_[i];
        A[i] = vec4(vec3(c.dir), c.radius * 0.001f);
        B[i] = vec4(c.tower, std::max(c.anvilRadius * 0.001f, 1.0f), c.anvil, c.seed);
    }
    float bright = 0.0f;
    for (const vec3& c : b.surf.bandColors) bright = std::max(bright, glm::dot(c, vec3(0.3f, 0.5f, 0.2f)));
    auto fill = [&](int k, int from, int to) {
        map_.use();
        setClouds(r, map_, b, simTime, sunB.z);
        map_.set("uLevel", k);
        map_.set("uSize", MAP_N);
        map_.set("uRows", ivec2(from, to));
        map_.set("uN", vec3(squares_[k].n));
        map_.set("uE1", vec3(squares_[k].e1));
        map_.set("uE2", vec3(squares_[k].e2));
        map_.set("uHalf", (float)(HALF[k] * cell));
        map_.set("uRkm", (float)(b.radius * 0.001));
        map_.set("uCell", (float)cell);
        map_.set("uBright", bright * 1.05f);
        map_.set("uCells", (int)cells_.size());
        if (!cells_.empty()) map_.setArr("uCellA", A, (int)cells_.size()), map_.setArr("uCellB", B, (int)cells_.size());
        const double lat = std::asin(std::clamp(n.z, -1.0, 1.0)), way = giants::jet(b, lat + 0.04) - giants::jet(b, lat) >= 0.0 ? 1.0 : -1.0;
        map_.set("uAlong", vec3(glm::normalize(glm::cross(dvec3(0, 0, way), n + dvec3(1e-6, 0, 0)))));
        glBindImageTexture(0, mapA_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        glBindImageTexture(1, mapB_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        glDispatchCompute(MAP_N / 8, (to - from + 7) / 8, 1);
        glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    };
    for (int k = LEVELS - 1; k >= 0; k--) {
        Square& q = squares_[k];
        const double off = q.valid ? glm::length(n - q.n) * b.radius * 0.001 : 1e30;
        if (!leap && off < 0.22 * HALF[k] * cell) continue;
        q.valid = true;
        q.n = n;
        q.e1 = glm::normalize(glm::cross(std::abs(n.z) < 0.95 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), n));
        q.e2 = glm::cross(n, q.e1);
        q.step = 0;
        fill(k, 0, MAP_N);
    }
    static const int order[4] = {0, 1, 0, 2};
    for (int i = std::abs(passed) > 100.0 ? 4 : std::abs(passed) > 10.0 ? 2 : 1; i > 0; i--) {
        const int k = order[turn_++ & 3];
        Square& q = squares_[k];
        fill(k, q.step * MAP_N / PIECES, (q.step + 1) * MAP_N / PIECES);
        q.step = (q.step + 1) % PIECES;
    }
}

void GiantRenderer::updateLightning(const Body& b, const dvec3& camB, double now) {
    const double dt = std::clamp(now - wall_, 0.0, 0.25);
    wall_ = now;
    const bool hold = getenv("HOLD_FLASH") != nullptr; // (testing: a flash that lasts)
    std::erase_if(flashes_, [&](const Flash& f) { return now - f.start > (hold ? 20.0 : f.dur + 0.5); });
    if (getenv("NO_LIGHTNING")) return;
    auto rnd = [&] { dice_ = splitmix64(dice_); return (double)(dice_ >> 11) * (1.0 / 9007199254740992.0); };
    const double unit = giants::cloudUnit(b);
    double total = 0.0;
    std::vector<double> weight;
    for (const giants::Cell& c : cells_) {
        const double d = glm::length(c.dir * b.radius - camB) / 900000.0;
        total += (c.tower > 0.45f ? c.tower : 0.0) / (1.0 + d * d);
        weight.push_back(total);
    }
    if (total <= 0.0 || (hold ? !flashes_.empty() : rnd() > std::min(total * 0.8, 3.0) * dt || flashes_.size() >= 4)) return;
    const double pick = rnd() * total;
    const size_t k = std::min((size_t)(std::lower_bound(weight.begin(), weight.end(), pick) - weight.begin()), cells_.size() - 1);
    const giants::Cell& c = cells_[k];
    const dvec3 e = glm::normalize(glm::cross(c.dir, dvec3(0.3, 0.5, 0.8))), f = glm::cross(c.dir, e);
    flashes_.push_back({c.dir * (b.radius + unit * (-0.5 + 1.3 * rnd())) + (e * (rnd() - 0.5) + f * (rnd() - 0.5)) * (1.5 * c.radius), now, 0.1 + 0.45 * rnd(), (float)(0.5 + rnd())});
}

// Light of the rings on the clouds under the camera, as a part of sunlight: at night the brightest there is.
static double ringShine(const Body& b, const dvec3& up, const dvec3& sun) {
    if (!b.rings) return 0.0;
    const dvec3 n = b.spinAxis, e1 = glm::normalize(glm::cross(std::abs(n.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), n)), e2 = glm::cross(n, e1), at = up * b.radius;
    const double nl = glm::dot(n, sun);
    double sum = 0.0;
    const int RADII = 6, TURNS = 60;
    for (int i = 0; i < RADII; i++) {
        const double dr = (b.ringOuter - b.ringInner) / RADII, r = b.ringInner + (i + 0.5) * dr;
        for (int k = 0; k < TURNS; k++) {
            const double a = 2.0 * PI * k / TURNS, area = r * dr * 2.0 * PI / TURNS;
            const dvec3 p = (e1 * std::cos(a) + e2 * std::sin(a)) * r;
            dvec3 v = p - at;
            const double d = glm::length(v);
            v /= d;
            const double high = glm::dot(up, v), along = -glm::dot(p, sun);
            if (high <= 0.0) continue;
            const double lit = along > 0.0 ? smoothstepd(0.96, 1.04, glm::length(p + sun * along) / b.radius) : 1.0; // (not in the planet's shadow)
            const bool same = nl * -glm::dot(n, v) > 0.0;
            // (As thick and bright as system/ring.frag has them on the average.)
            sum += 0.5 * (same ? 0.15 + 0.85 * std::abs(nl) : 0.17) / PI * lit * area * std::abs(glm::dot(n, v)) / (d * d) * high;
        }
    }
    return sum;
}

void GiantRenderer::render(Renderer& r, const FrameView& v, const StarSystem& sys, int index, double simTime, PlanetRenderer& planets, float fade) {
    const Body& b = sys.bodies[index];
    const Texture& noise = planets.cloudNoise(); // (makes it when it is not there yet: before any shader is set up here)
    targets(v.width, v.height);
    frame_++;
    const double unit = giants::cloudUnit(b), cell = unit / 27000.0, WRAP = 5504.0 * cell; // (km)
    const dmat3 bodyRot = glm::mat3_cast(b.orientation(simTime)), toBody = glm::transpose(bodyRot);
    const dvec3 centerRel = sys.bodyPos(index) - v.camPos, camB = toBody * -centerRel, up = glm::normalize(-centerRel);
    dvec3 light(0, 0, 1);
    const double E = sys.irradiance(b.pos, &light), alt = glm::length(centerRel) - b.radius;
    vec3 lightColor(1.0f);
    double best = 0.0;
    for (int k : sys.stars()) {
        const Body& s = sys.bodies[k];
        const double e = s.luminosity / glm::dot(s.pos - b.pos, s.pos - b.pos);
        if (e > best) best = e, lightColor = blackbodyColor(s.temperature);
    }
    const dvec3 sunB = toBody * light;
    // The clouds go with the jet where the camera is, slide against each other and well up.
    const bool same = body_ == b.id;
    const double passed = same ? simTime - time_ : 0.0;
    const bool leap = !same || std::abs(passed) > 1800.0;
    body_ = b.id;
    time_ = simTime;
    const dvec3 n = glm::normalize(camB), east = glm::normalize(glm::cross(std::abs(n.z) < 0.999 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), n)), north = glm::cross(n, east);
    const double lat = std::asin(std::clamp(n.z, -1.0, 1.0)), dt = std::clamp(passed, -21600.0, 21600.0) * 0.001; // (m/s to km)
    const dvec3 drift = -east * (giants::jet(b, lat) * b.radius * std::cos(lat)) * dt;
    auto go = [&](dvec3& p, const dvec3& by) { p = glm::mod(p + by, dvec3(WRAP)); };
    go(pattern_, drift);
    go(evo_[0], (east * 7.0 - n * 4.0) * dt);
    go(evo_[1], (east * -4.0 + north * 6.0 - n * 2.0) * dt);
    go(evo_[2], (n * -11.0 + north * 2.0) * dt);
    updateMaps(r, b, camB, sunB, simTime, passed, leap);
    updateLightning(b, camB, v.time);
    gpuProfile("giant maps");

    const int block = getenv("CLOUD_BLOCK") ? std::clamp(atoi(getenv("CLOUD_BLOCK")), 2, 4) : 3;
    static const ivec2 order2[4] = {{0, 0}, {1, 1}, {1, 0}, {0, 1}}, order3[9] = {{1, 1}, {0, 2}, {2, 0}, {0, 0}, {2, 2}, {0, 1}, {2, 1}, {1, 0}, {1, 2}};
    const ivec2 sub = block == 2 ? order2[frame_ & 3] : block == 3 ? order3[frame_ % 9] : ivec2((int)(frame_ * 5 % 16) % 4, (int)(frame_ * 5 % 16) / 4);
    const double pxAngle = 2.0 * std::tan(v.fovY * 0.5) / v.height;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    // (Blending on, with factors that amount to none: see PlanetRenderer::renderAtmospheres.)
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ZERO);
    rawFbo_.bind();
    const GLenum bufs[3] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
    glDrawBuffers(3, bufs);
    glViewport(0, 0, (w_ + block - 1) / block, (h_ + block - 1) / block);
    Shader& s = sky_;
    s.use();
    s.set("uR", (float)(b.radius * 0.001));
    s.set("uU", (float)(unit * 0.001));
    s.set("uGasH", (float)(b.atm.scaleHeightR * 0.001));
    s.set("uGasR", b.atm.rayleigh * 1000.0f);
    s.set("uGasM", b.atm.mie * 1000.0f);
    s.set("uGasO", b.atm.ozone * 550.0f); // (some of it is over the clouds of the globe seen from afar, too)
    s.set("uSunB", vec3(sunB));
    s.set("uSunDir", vec3(light));
    setMaps(s, cell);
    s.set("uMapA", 0);
    mapA_.bind(0);
    s.set("uMapB", 1);
    mapB_.bind(1);
    s.set("uCloudNoise", 4);
    noise.bind(4);
    planets.setEclipses(s, sys, index, simTime);
    s.set("uRingRadii", b.rings ? vec2((float)(b.ringInner * 0.001), (float)(b.ringOuter * 0.001)) : vec2(0.0f));
    s.set("uWall", (float)std::fmod(v.time, 3600.0));
    s.set("uPat", vec3(glm::mod(camB * 0.001 + pattern_, dvec3(WRAP))));
    vec3 evo[3] = {vec3(evo_[0]), vec3(evo_[1]), vec3(evo_[2])};
    s.setArr("uEvo", evo, 3);
    s.set("uCell", (float)cell);
    s.set("uSub", sub);
    s.set("uBlock", block);
    s.set("uJitter", (float)glm::fract((double)(frame_ % 4096) * 0.61803399));
    s.set("uFast", std::abs(passed) > 3.0 ? 1 : 0);
    s.set("uPxAngle", (float)pxAngle);
    s.set("uH0", (float)(alt * 0.001));
    s.set("uUp", vec3(up));
    s.set("uToBody", mat3(toBody));
    s.set("uCamB", vec3(camB * 0.001));
    vec4 fl[4];
    int nf = 0;
    for (const Flash& f : flashes_) {
        // Return strokes: sharp pulses, and a dimmer current between them.
        const double t = v.time - f.start, I = getenv("HOLD_FLASH") ? 0.5 : (t < f.dur ? 0.25 : 0.25 * std::exp(-(t - f.dur) / 0.08)) + std::exp(-std::fmod(t, 0.13) / 0.035) * (t < f.dur ? 1.0 : 0.0);
        // (Held at night to some times what white is just then, see PlanetRenderer::setLightning.)
        const double w = 260.0, shown = W_TO_SCENE * r.exposure(), held = w * 7.0 / (7.0 + w * shown);
        if (nf < 4) fl[nf++] = vec4(vec3((f.at - camB) * 0.001), (float)(I * f.strength * held / std::max(E, 1e-3)));
    }
    s.set("uRingShine", b.ringColor * (float)(ringShine(b, up, light) * fade));
    s.set("uFlashCount", nf);
    if (nf) s.setArr("uFlashes", fl, nf);
    r.drawFullscreen();
    gpuProfile("giant sky");

    const int prev = cur_;
    cur_ = 1 - cur_;
    fbo_[cur_].bind();
    glDrawBuffers(2, bufs);
    glViewport(0, 0, w_, h_);
    Shader& q = resolve_;
    q.use();
    q.set("uNoScene", 1);
    q.set("uDepth", 0);
    r.depthCopy().bind(0);
    q.set("uRawCol", 1);
    rawCol_.bind(1);
    q.set("uRawDist", 4);
    rawDist_.bind(4);
    q.set("uPrevCol", 2);
    col_[prev].bind(2);
    q.set("uPrevInfo", 3);
    info_[prev].bind(3);
    q.set("uSub", sub);
    q.set("uBlock", block);
    const dmat3 toPrev = prev_.bodyRot * glm::transpose(bodyRot);
    const dvec3 shift = prev_.centerRel - toPrev * centerRel + prev_.bodyRot * (drift * 1000.0);
    const bool jumped = glm::length(shift) > 0.4 * std::max(alt + 2.0 * unit, unit) || (std::abs(passed) > 300.0 && std::abs(passed_) < 300.0); // (somewhere else altogether, or some time)
    passed_ = passed;
    q.set("uHistory", !jumped && prev_.body == b.id && prev_.frame + 1 == frame_ && !leap && !getenv("NO_CLOUD_TAA") ? 1 : 0);
    q.set("uPrevViewProj", prev_.viewProj);
    q.set("uToPrev", mat3(toPrev));
    q.set("uPrevShift", vec3(shift));
    r.drawFullscreen();
    prev_.body = b.id;
    prev_.frame = frame_;
    prev_.viewProj = v.viewProj;
    prev_.bodyRot = bodyRot;
    prev_.centerRel = centerRel;

    r.bindColorOnlyFbo();
    glBlendFunc(GL_ONE, GL_SRC1_COLOR);
    show_.use();
    show_.set("uCol", 0);
    col_[cur_].bind(0);
    show_.set("uGlow", 1);
    rawGlow_.bind(1);
    show_.set("uGlowBlock", nf ? block : 0);
    show_.set("uGlowSub", sub);
    show_.set("uSunColor", lightColor);
    show_.set("uSunIrr", (float)(E * W_TO_SCENE));
    show_.set("uFade", fade);
    r.drawFullscreen();
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    r.bindSceneFbo();
    gpuProfile("giant resolve");
}
