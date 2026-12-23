#include "render/small_renderer.h"
#include "render/system_renderer.h"
#include "system/small_bodies.h"
#include "core/jobs.h"
#include "core/rng.h"
#include <algorithm>
#include <cmath>

using namespace units;

bool SmallRenderer::init() {
    bool ok = belt_.loadGraphics("system/belt.vert", "system/point.frag");
    ok &= puff_.loadGraphics("system/comet_puff.vert", "system/comet_puff.frag");
    ok &= strand_.loadGraphics("system/comet_strand.vert", "system/comet_strand.frag");
    ok &= coma_.loadGraphics("post/fullscreen.vert", "system/comet_coma.frag");
    ok &= show_.loadGraphics("post/fullscreen.vert", "system/comet_show.frag");
    glGenVertexArrays(1, &puffVao_);
    glGenBuffers(1, &puffVbo_);
    glBindVertexArray(puffVao_);
    glBindBuffer(GL_ARRAY_BUFFER, puffVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Puff), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Puff), (void*)16);
    glVertexAttribDivisor(0, 1);
    glVertexAttribDivisor(1, 1);
    glGenVertexArrays(1, &strandVao_);
    glGenBuffers(1, &strandVbo_);
    glBindVertexArray(strandVao_);
    glBindBuffer(GL_ARRAY_BUFFER, strandVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Strand), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Strand), (void*)12);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Strand), (void*)24);
    glBindVertexArray(0);
    return ok;
}

void SmallRenderer::reload() {
    belt_.reload();
    puff_.reload();
    strand_.reload();
    coma_.reload();
    show_.reload();
}

// ---------------- Belts ----------------

void SmallRenderer::fill(Swarm& s, const Belt& b, double t) {
    std::vector<float> d;
    d.reserve((size_t)b.count * 8);
    for (const BeltDot& o : beltDots(b, t))
        for (double q : {o.a / AU, o.e, o.inc, o.lan, o.peri, o.M, o.n * 1e6, o.bright}) d.push_back((float)q);
    if (!s.vao) {
        glGenVertexArrays(1, &s.vao);
        glGenBuffers(1, &s.vbo);
        glBindVertexArray(s.vao);
        glBindBuffer(GL_ARRAY_BUFFER, s.vbo);
        for (int k = 0; k < 2; k++) {
            glEnableVertexAttribArray(k);
            glVertexAttribPointer(k, 4, GL_FLOAT, GL_FALSE, 32, (void*)(size_t)(k * 16));
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER, s.vbo);
    glBufferData(GL_ARRAY_BUFFER, d.size() * 4, d.data(), GL_STATIC_DRAW);
    s.seed = b.seed;
    s.count = b.count;
    s.base = t;
}

void SmallRenderer::renderBelts(Renderer& r, const FrameView& v, World& w, float alpha) {
    if (!w.system || !showBelts || alpha <= 0.0f || w.system->belts.empty()) return;
    (void)r;
    const StarSystem& sys = *w.system;
    if (swarms_.size() < sys.belts.size()) swarms_.resize(sys.belts.size());
    belt_.use();
    for (size_t i = 0; i < sys.belts.size(); i++) {
        const Belt& b = sys.belts[i];
        Swarm& s = swarms_[i];
        if (!b.count) continue;
        if (s.seed != b.seed || std::abs(w.simTime - s.base) > 4e7) fill(s, b, w.simTime);
        dvec3 c = sys.bodies[0].pos;
        if (b.parent < 0) c = (sys.bodies[0].pos * sys.bodies[0].mass + sys.bodies[1].pos * sys.bodies[1].mass) / (sys.bodies[0].mass + sys.bodies[1].mass);
        dvec3 rel = (sys.origin + c) - v.camPos;
        double px = b.aOut / std::max(glm::length(rel), b.aOut * 0.2) / (2.0 * std::tan(v.fovY * 0.5) / v.height);
        float a = alpha * (float)smoothstepd(12.0, 60.0, px);
        if (a <= 0.0f) continue;
        belt_.set("uCenter", vec3(rel / AU));
        belt_.set("uFrame", mat3(glm::mat3_cast(b.frame)));
        belt_.set("uSince", (float)((w.simTime - s.base) * 1e-6));
        belt_.set("uColor", b.color * a);
        glBindVertexArray(s.vao);
        glDrawArrays(GL_POINTS, 0, s.count);
    }
    glBindVertexArray(0);
}

// ---------------- Comets ----------------

static double noise1(double x, uint64_t seed) {
    double f = std::floor(x), t = x - f;
    auto at = [&](double i) { return (double)(hashCombine(seed, (uint64_t)(int64_t)i) >> 11) * 0x1.0p-53; };
    return lerpd(at(f), at(f + 1.0), t * t * (3.0 - 2.0 * t));
}

void SmallRenderer::renderComets(Renderer& r, const FrameView& v, World& w, SystemRenderer& sr, float starGain) {
    if (!w.system) return;
    StarSystem& sys = *w.system;
    struct Live { int index; double act, size, flux, dist; dvec3 rel; };
    std::vector<Live> live;
    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (!b.alive || b.type != BodyType::Comet) continue;
        double E = sys.irradiance(b.pos), act = cometActivity(E) * b.active;
        if (act < 3e-4) continue;
        dvec3 rel = sys.bodyPos((int)i) - v.camPos;
        // How much dust: the "A f rho" of the astronomers (m), the light it scatters times how
        // far out one measures it, which hardly depends on how far that is.
        // (Seen from afar more is made of it than there would be.)
        double from = glm::length(rel), more = lerpd(1.0, 220.0, smoothstepd(std::log(400.0), std::log(2e5), std::log(std::max(from / b.radius, 1.0))));
        double afrho = std::min(2.2 * act * std::pow(b.radius / 3e3, 2.0) * more, 3.0e4);
        live.push_back({(int)i, act, afrho, E / 1361.0, from, rel});
    }
    if (live.empty()) return;
    const double frameSim = std::abs(w.simTime - lastTime_);
    lastTime_ = w.simTime;
    const int W = std::max(v.width / 2, 1), H = std::max(v.height / 2, 1);
    if (W != lightW_ || H != lightH_) {
        lightW_ = W, lightH_ = H;
        light_.create2D(W, H, GL_RGBA16F);
        light_.filter(GL_LINEAR, GL_LINEAR);
        light_.wrap(GL_CLAMP_TO_EDGE);
        lightFbo_.create();
        lightFbo_.attach(GL_COLOR_ATTACHMENT0, light_);
        lightFbo_.complete();
    }
    r.snapshotDepth();
    const double pxAngle = 2.0 * std::tan(v.fovY * 0.5) / H;
    for (const Live& c : live) {
        const Body& b = sys.bodies[c.index];
        dvec3 sunDir(1, 0, 0); // towards the star
        sys.irradiance(b.pos, &sunDir);
        dvec3 centre = sys.bodies[0].pos, cv = sys.bodies[0].vel;
        double M = sys.bodies[0].mass;
        if (b.parent < 0 && sys.bodies.size() > 1) {
            double m2 = sys.bodies[1].mass;
            centre = (centre * M + sys.bodies[1].pos * m2) / (M + m2);
            cv = (cv * M + sys.bodies[1].vel * m2) / (M + m2);
            M += m2;
        }
        const double mu = G * M;
        const dvec3 R0 = b.pos - centre, V0 = b.vel - cv;
        const vec3 star = blackbodyColor(sys.bodies[0].temperature);

        std::vector<Puff> puffs;
        // ---- Dust tail. Grains leave with the gas, and from then on each goes its own way: light
        // pushes on them, on small ones nearly as hard as gravity pulls (beta: how nearly), so
        // they fall behind, the smaller the faster, the older the farther.
        const double tail = glm::length(R0); // (its size goes with the distance from the star)
        if (c.dist > b.radius * 3000.0) {
            const int N = 2400;
            const double old = 95.0 * DAY * std::pow(std::max(tail / AU, 0.05), 1.5) / std::sqrt(M / M_SUN) * 0.9;
            std::vector<Puff> all(N);
            JobSystem::get().parallelFor(N / 60, [&](int block) {
                for (int i = block * 60; i < block * 60 + 60; i++) {
                    double u = (i + 0.5) / N, q = std::fmod(i * 0.6180339887498949, 1.0), age = old * u * u;
                    double beta = 0.012 * std::pow(0.85 / 0.012, q);
                    uint64_t hs = hashCombine(b.id, (uint64_t)i);
                    dvec3 x = R0, y = V0;
                    keplerDrift(mu, x, y, -age);
                    double then = cometActivity(sys.bodies[0].luminosity / (4.0 * PI * glm::length2(x))) * b.active;
                    // Speed the gas gives it, away from the sunny side mostly.
                    double speed = 420.0 * std::sqrt(beta) * std::pow(AU / std::max(glm::length(x), 0.02 * AU), 0.5) * 1.3;
                    auto h1 = [&](int k) { return (double)(hashCombine(hs, (uint64_t)k) >> 11) * 0x1.0p-53 * 2.0 - 1.0; };
                    dvec3 dir(h1(1), h1(2), h1(3));
                    double dl = glm::length(dir);
                    if (dl > 1e-6) dir *= std::min(1.0, dl) / dl * 0.55;
                    y += dir * speed;
                    keplerDrift(mu * (1.0 - beta), x, y, age);
                    // Outbursts, and the turning of the nucleus, leave their marks in it.
                    double born = w.simTime - age, mark = 0.45 + 0.75 * noise1(born / (std::abs(b.rotPeriod) * 9.0), b.id) + 0.5 * noise1(born / (std::abs(b.rotPeriod) * 2.6), b.id + 1);
                    Puff p;
                    p.pos = vec3(c.rel + (x - R0));
                    p.sigma = (float)(speed * age * 0.42 + 2.0e6 + 0.012 * glm::length(x - R0));
                    double out = PI * std::min(500.0 * then * std::pow(b.radius / 3e3, 2.0), 3.0e4) * 420.0; // m2 a second
                    p.area = (float)(out * old * 2.0 * u / N * mark * 75.0 * smoothstepd(1.0, 0.82, u));
                    p.kind = 0;
                    all[i] = p;
                }
            });
            for (const Puff& p : all)
                if (std::isfinite(p.sigma) && p.sigma < 0.35f * glm::length(p.pos)) puffs.push_back(p);
        }
        // ---- Jets, from a few weak spots of the crust while the sun is on them.
        if (c.dist < b.radius * 4000.0) {
            dquat turn = b.orientation(w.simTime);
            Rng q(hashCombine(b.id, 0x7E75ull));
            int jets = q.irange(4, 8);
            for (int j = 0; j < jets; j++) {
                dvec3 d = glm::normalize(dvec3(q.normal(), q.normal(), q.normal() * 0.7));
                double strength = q.range(0.4, 1.3), wide = q.range(0.07, 0.16);
                double foot = b.radius + sr.surfaceHeight(w, c.index, d);
                dvec3 n = turn * d;
                double lit = smoothstepd(-0.15, 0.35, glm::dot(n, sunDir));
                if (lit <= 0.0) continue;
                dvec3 lean = glm::normalize(n * 1.0 + sunDir * 0.25);
                for (int k = 0; k < 30; k++) {
                    double s = b.radius * 0.05 * std::pow(1.30, k), sig = s * wide + 0.02 * b.radius;
                    dvec3 at = c.rel + n * foot + lean * s;
                    double column = 0.9 * strength * lit * c.size / (s + 0.5 * b.radius);
                    double step = s * 0.3 + 0.01 * b.radius;
                    if (sig > 0.4 * glm::length(at)) continue;
                    puffs.push_back({vec3(at), (float)sig, (float)(column * sig * 2.5 * step), 0.0f});
                }
            }
        }
        // ---- Ion tail: gas stripped of electrons is swept straight away from the star by the
        // wind that blows from it, several hundred kilometres a second fast, in rays and waves.
        std::vector<Strand> strands;
        std::vector<int> first, count;
        if (c.dist > b.radius * 3000.0) {
            const double wind = 4.0e5, L = 3.2e10 * std::pow(std::clamp(c.act * std::pow(b.radius / 3e3, 2.0), 0.02, 40.0), 0.3) * std::clamp(std::pow(tail / AU, 0.5), 0.3, 1.2);
            dvec3 axis = glm::normalize(-sunDir * wind - V0);
            dvec3 e1 = glm::normalize(glm::cross(axis, std::abs(axis.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0))), e2 = glm::cross(axis, e1);
            const int rays = 19, SEG = 44;
            const double wave = 0.22 * L;
            const float calm = (float)(1.0 / (1.0 + std::pow(frameSim * wind / (0.12 * wave), 2.0))); // (time flies: no waves to be seen)
            const double phase = std::fmod(w.simTime * wind / wave, 4096.0);
            for (int k = 0; k < rays; k++) {
                Rng q(hashCombine(b.id, 0x1077ull + k));
                double ang = q.uniform() * TAU, spread = k ? q.range(0.1, 1.0) : 0.0, bright = k ? q.range(0.15, 1.0) * (1.25 - 0.6 * spread) : 1.4, ph = q.uniform() * TAU, reach = q.range(0.55, 1.15);
                dvec3 side = e1 * std::cos(ang) + e2 * std::sin(ang), other = glm::cross(axis, side);
                first.push_back((int)strands.size());
                std::vector<dvec3> line(SEG + 1);
                for (int i = 0; i <= SEG; i++) {
                    double u = (double)i / SEG, s = L * 2.6 * u * u + 4e6;
                    double fan = 0.046 * L * spread * std::pow(s / L, 0.70), wv = calm * 0.012 * s * std::sin(TAU * (s / wave - phase) + ph);
                    line[i] = axis * s + side * (fan + wv) + other * (calm * 0.007 * s * std::sin(TAU * (s / wave * 1.7 - phase * 1.7) + ph * 2.0));
                }
                for (int i = 0; i <= SEG; i++) {
                    double u = (double)i / SEG, s = L * 2.6 * u * u + 4e6;
                    dvec3 at = c.rel + line[i], al = line[std::min(i + 1, SEG)] - line[std::max(i - 1, 0)];
                    double half = 6.0e6 + 0.0045 * s;
                    double knots = lerpd(1.0, 0.45 + 1.1 * noise1(s / wave * 2.3 - phase * 2.3 + 1e6, b.id + 77 + k), calm);
                    double I = 3.4e-6 * std::pow(std::min(c.act * std::pow(b.radius / 3e3, 2.0), 30.0), 0.65) * bright * knots * std::exp(-s / (L * reach)) * std::pow(3e7 / half, 0.55) * smoothstepd(1.0, 0.8, u);
                    if (half > 0.4 * glm::length(at)) I = 0;
                    for (int m = -1; m <= 1; m += 2) strands.push_back({vec3(at), vec3(glm::normalize(al)), (float)m, (float)half, (float)(I / std::max(c.flux, 1e-6) * std::min(c.flux, 3.0)), 0.0f});
                }
                count.push_back((SEG + 1) * 2);
            }
        }

        // ---- Gather the light of it all, then show it: from the bright core to the last wisps
        // there are far too many shades for any screen, so they are squeezed together, as the eye
        // (or a long exposure) does.
        lightFbo_.bind();
        glViewport(0, 0, W, H);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        coma_.use();
        coma_.set("uDepth", 0);
        r.depthCopy().bind(0);
        coma_.set("uCenter", vec3(c.rel));
        coma_.set("uAfrho", (float)c.size);
        coma_.set("uCore", (float)(b.radius * 0.8));
        coma_.set("uPixel", (float)pxAngle);
        coma_.set("uReach", (float)std::clamp(9e8 * std::pow(c.size / 300.0, 0.35), 1.5e8, 5e9));
        coma_.set("uGas", (float)(1.8 * std::clamp(c.act, 0.0, 6.0) / std::max(c.act, 1e-6)));
        r.drawFullscreen();
        if (!puffs.empty()) {
            puff_.use();
            puff_.set("uDepth", 0);
            puff_.set("uPixel", (float)pxAngle);
            glBindVertexArray(puffVao_);
            glBindBuffer(GL_ARRAY_BUFFER, puffVbo_);
            glBufferData(GL_ARRAY_BUFFER, puffs.size() * sizeof(Puff), puffs.data(), GL_STREAM_DRAW);
            glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)puffs.size());
        }
        if (!strands.empty()) {
            strand_.use();
            strand_.set("uDepth", 0);
            glBindVertexArray(strandVao_);
            glBindBuffer(GL_ARRAY_BUFFER, strandVbo_);
            glBufferData(GL_ARRAY_BUFFER, strands.size() * sizeof(Strand), strands.data(), GL_STREAM_DRAW);
            glMultiDrawArrays(GL_TRIANGLE_STRIP, first.data(), count.data(), (GLsizei)first.size());
        }
        glBindVertexArray(0);
        r.bindSceneFbo();
        glViewport(0, 0, v.width, v.height);
        show_.use();
        show_.set("uLight", 0);
        light_.bind(0);
        show_.set("uSunDir", vec3(sunDir));
        show_.set("uStar", star);
        show_.set("uFlux", (float)c.flux);
        show_.set("uReal", (float)(c.flux * 1361.0 / PI * W_TO_SCENE));
        show_.set("uGain", starGain);
        // Close to the nucleus, in its light, one sees the haze as it is and no more.
        show_.set("uMost", (float)lerpd(0.05, 1.5, smoothstepd(std::log(200.0), std::log(3e4), std::log(std::max(c.dist / b.radius, 1.0)))));
        r.drawFullscreen();
    }
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
}
