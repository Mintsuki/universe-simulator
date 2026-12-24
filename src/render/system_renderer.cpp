#include "system/giant_weather.h"
#include "render/system_renderer.h"
#include "core/rng.h"
#include "render/planet_renderer.h"
#include "render/compact_renderer.h"
#include "render/small_renderer.h"
#include "system/small_bodies.h"
#include "system/system.h"
#include "core/log.h"
#include <algorithm>

using namespace units;

SystemRenderer::SystemRenderer() = default;
SystemRenderer::~SystemRenderer() = default;

bool SystemRenderer::init(Renderer& r) {
    bool ok = true;
    ok &= point_.loadGraphics("system/point.vert", "system/point.frag");
    ok &= orbit_.loadGraphics("system/orbit.vert", "system/orbit.frag");
    ok &= star_.loadGraphics("system/sphere.vert", "system/star.frag");
    ok &= giant_.loadGraphics("system/sphere.vert", "system/giant.frag");
    ok &= rocky_.loadGraphics("system/sphere.vert", "system/rocky_simple.frag");
    ok &= glare_.loadGraphics("system/glare.vert", "system/glare.frag");
    ok &= ring_.loadGraphics("system/ring.vert", "system/ring.frag");
    {
        std::vector<float> rv;
        const int SEG = 512;
        for (int i = 0; i <= SEG; i++) {
            float a = (float)(TAU * i / SEG);
            rv.insert(rv.end(), {std::cos(a), std::sin(a), 0.0f, std::cos(a), std::sin(a), 1.0f});
        }
        ringVerts_ = (SEG + 1) * 2;
        glGenVertexArrays(1, &ringVao_);
        glGenBuffers(1, &ringVbo_);
        glBindVertexArray(ringVao_);
        glBindBuffer(GL_ARRAY_BUFFER, ringVbo_);
        glBufferData(GL_ARRAY_BUFFER, rv.size() * 4, rv.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (void*)0);
        glBindVertexArray(0);
    }

    glGenVertexArrays(1, &pointVao_);
    glGenBuffers(1, &pointVbo_);
    glBindVertexArray(pointVao_);
    glBindBuffer(GL_ARRAY_BUFFER, pointVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)(4 * sizeof(float)));

    glGenVertexArrays(1, &orbitVao_);
    glGenBuffers(1, &orbitVbo_);
    glBindVertexArray(orbitVao_);
    glBindBuffer(GL_ARRAY_BUFFER, orbitVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(3 * sizeof(float)));
    glBindVertexArray(0);
    buildSphere();

    planets_ = std::make_unique<PlanetRenderer>();
    small_ = std::make_unique<SmallRenderer>();
    ok &= small_->init();
    ok &= planets_->init(r);
    compact_ = std::make_unique<CompactRenderer>();
    ok &= compact_->init();
    return ok;
}

void SystemRenderer::reload() {
    point_.reload();
    orbit_.reload();
    star_.reload();
    giant_.reload();
    rocky_.reload();
    glare_.reload();
    ring_.reload();
    if (planets_) planets_->reload();
    if (small_) small_->reload();
    if (compact_) compact_->reload();
}

void SystemRenderer::buildSphere() {
    const int N = 48;
    std::vector<float> v;
    std::vector<uint32_t> idx;
    for (int f = 0; f < 6; f++) {
        uint32_t base = (uint32_t)(v.size() / 3);
        for (int j = 0; j <= N; j++)
            for (int i = 0; i <= N; i++) {
                dvec3 d = cubeToSphere(f, -1.0 + 2.0 * i / N, -1.0 + 2.0 * j / N);
                v.push_back((float)d.x);
                v.push_back((float)d.y);
                v.push_back((float)d.z);
            }
        for (int j = 0; j < N; j++)
            for (int i = 0; i < N; i++) {
                uint32_t a = base + j * (N + 1) + i, b = a + 1, c = a + (N + 1), d = c + 1;
                idx.insert(idx.end(), {a, b, d, a, d, c});
            }
    }
    glGenVertexArrays(1, &sphereVao_);
    glGenBuffers(1, &sphereVbo_);
    glGenBuffers(1, &sphereIbo_);
    glBindVertexArray(sphereVao_);
    glBindBuffer(GL_ARRAY_BUFFER, sphereVbo_);
    glBufferData(GL_ARRAY_BUFFER, v.size() * 4, v.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (void*)0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sphereIbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * 4, idx.data(), GL_STATIC_DRAW);
    glBindVertexArray(0);
    sphereIndexCount_ = (int)idx.size();
}

static vec3 bodyColor(const Body& b) {
    switch (b.type) {
    case BodyType::Star: return blackbodyColor(b.temperature);
    case BodyType::GasGiant:
    case BodyType::IceGiant: return (b.surf.bandColors[0] + b.surf.bandColors[1]) * 0.5f;
    case BodyType::Terrestrial:
    case BodyType::Ocean: return vec3(0.45f, 0.55f, 0.75f);
    case BodyType::Venusian: return b.atm.cloudColor;
    case BodyType::Ice: return b.surf.iceColor;
    default: return b.surf.rockColor * 1.4f;
    }
}

double SystemRenderer::surfaceHeight(World& w, int body, const dvec3& dirBody) {
    if (!planets_ || !w.system) return 0.0;
    return planets_->surfaceHeight(w.system->bodies[body], dirBody);
}

void SystemRenderer::render(Renderer& r, const FrameView& v, World& w, int selectedBody, GalaxyRenderer& gal, float starGain) {
    screen_.clear();
    r.subjectWeight = 0.0;
    if (planets_) planets_->beginFrame(v.frame);
    if (!w.system) return;
    StarSystem& sys = *w.system;
    double pxAngle = 2.0 * std::tan(v.fovY * 0.5) / v.height;
    double simT = w.simTime;

    // A black hole or neutron star near enough to see its surroundings bent.
    const int cidx = compact_->prepare(r, v, w, gal);

    // What the picture is of, when that is one small bright disc before a black sky.
    double subject = 0.0, subjectE = 1.0, subjectAlbedo = 0.3, largest = 0.0;

    struct PointV { float x, y, z, flux, r, g, b; };
    std::vector<PointV> points;

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_GREATER);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (!b.alive) continue;
        dvec3 rel = sys.bodyPos((int)i) - v.camPos;
        double d = glm::length(rel);
        double angR = std::asin(std::min(b.radius / d, 1.0));
        double px = angR / pxAngle;
        BodyScreenInfo si{(int)i, vec2(0), (float)px, d, false, 1.0f};
        si.visible = v.project(rel, si.ndc);
        dvec3 lightDir(0, 0, 1);
        const double E = sys.irradiance(b.pos, &lightDir);
        double flux = 0; // of the point it is while unresolved
        if (px < 2.0) {
            if (b.type == BodyType::Star) flux = b.luminosity / (4.0 * PI * d * d) * W_TO_SCENE;
            else {
                double alpha = std::acos(std::clamp(glm::dot(-rel / d, lightDir), -1.0, 1.0));
                double phase = (std::sin(alpha) + (PI - alpha) * std::cos(alpha)) / PI;
                flux = (2.0 / 3.0) * b.albedo * E * b.radius * b.radius * phase / (d * d) * W_TO_SCENE;
            }
            if (b.small) {
                // Faint among the stars, if to be seen at all: shown on the same scale as they are.
                double seen = std::max(std::pow(flux / 6.4e-3, 0.6) * 3.0 * starGain, flux * r.exposure() / v.pixelSolidAngle);
                flux = seen * v.pixelSolidAngle / std::max(r.exposure(), 1e-30f);
                si.shows = (float)seen;
            }
        }
        screen_.push_back(si);
        if (b.type != BodyType::Star && px > 0.7) {
            largest = std::max(largest, px);
            const double seen = std::max(px, b.rings ? 0.7 * b.ringOuter / d / pxAngle : 0.0) * std::sqrt(0.5 + 0.5 * glm::dot(-rel / d, lightDir)); // (its sunlit part)
            const double edge = si.visible ? std::max(std::abs(si.ndc.x), std::abs(si.ndc.y)) : 2.0;
            const double most = b.type == BodyType::Comet ? 0.62 : 1.0; // (its haze is fainter than the dark lump in it)
            const double weight = most * smoothstepd(0.7, 4.0, seen) * (1.0 - smoothstepd(1.0, 1.15, edge));
            if (weight > subject) subject = weight, subjectE = E * W_TO_SCENE, subjectAlbedo = b.albedo;
        }
        if (b.small && px < 0.7 && (!si.visible || si.shows < 0.004f)) continue;
        // Traced through curved space further down.
        if (cidx >= 0 && ((int)i == cidx || compact_->behind(w, v, (int)i))) continue;

        vec3 lightColor(1.0f);
        {
            // Colour of the dominant star.
            double best = 0;
            for (int k : sys.stars()) {
                const Body& s = sys.bodies[k];
                double e = s.luminosity / glm::length2(s.pos - b.pos);
                if (e > best) { best = e; lightColor = blackbodyColor(s.temperature); }
            }
        }

        // Point sprite while unresolved.
        if (px < 2.0) {
            vec3 col = blackbodyColor(b.temperature);
            if (b.type != BodyType::Star) {
                col = bodyColor(b) * lightColor;
                col /= std::max(std::max(col.r, std::max(col.g, col.b)), 1e-3f);
            }
            float fade = (float)std::clamp(2.0 - px, 0.0, 1.0);
            vec3 rf = toF(rel);
            points.push_back({rf.x, rf.y, rf.z, (float)(flux * fade), col.r, col.g, col.b});
        }
        if (px < 0.7) continue;

        mat3 rot = mat3(glm::mat3_cast(b.orientation(simT)));
        if (b.type == BodyType::Star) {
            star_.use();
            star_.set("uCenter", toF(rel));
            star_.set("uRadius", (float)b.radius);
            star_.set("uBodyRot", rot);
            star_.set("uColor", blackbodyColor(b.temperature));
            // A disc more than a few dozen pixels across is viewed as through a filter.
            star_.set("uWhiteBalance", r.whiteBalance);
            star_.set("uResolved", (float)smoothstepd(12.0, 60.0, b.radius / std::max(glm::length(sys.bodyPos((int)i) - v.camPos), b.radius) / pxAngle));
            double radiance = b.luminosity / (4.0 * PI * b.radius * b.radius) / PI * W_TO_SCENE;
            star_.set("uRadiance", (float)radiance);
            star_.set("uNoise3D", 5);
            star_.set("uTime", (float)std::fmod(simT, 1e5));
            star_.set("uSeed", (float)(b.id % 997) * 0.13f);
            r.noise3D().bind(5);
        } else if (b.type == BodyType::GasGiant || b.type == BodyType::IceGiant) {
            giant_.use();
            giant_.set("uCenter", toF(rel));
            giant_.set("uRadius", (float)b.radius);
            giant_.set("uBodyRot", rot);
            giant_.set("uLightDir", toF(lightDir));
            giant_.set("uIrradiance", (float)(E * W_TO_SCENE));
            giant_.set("uLightColor", lightColor);
            giant_.setArr("uBand", b.surf.bandColors, 4);
            giant_.set("uBandCount", b.surf.bandCount);
            giant_.set("uTurb", b.surf.turbulence);
            giant_.set("uSeed", (float)(b.surf.seed % 1000) * 0.0137f);
            {
                // Band weather: a two-phase flow map (bounded shear, re-forming each
                // epoch), with the phases computed here in double precision.
                const double P = 5.0e5;
                double x = simT / P;
                giant_.set("uPhase0", (float)((x - std::floor(x)) * P));
                giant_.set("uPhase1", (float)((x + 0.5 - std::floor(x + 0.5)) * P));
                giant_.set("uEpoch0", (float)std::fmod(std::floor(x), 97.0));
                giant_.set("uEpoch1", (float)std::fmod(std::floor(x + 0.5) + 0.5, 97.0));
                giant_.set("uPhaseW", (float)(1.0 - std::abs((x - std::floor(x)) * 2.0 - 1.0)));
                // Clouds of ice last a day or two.
                const double ICE = 1.1e5;
                x = simT / ICE;
                giant_.set("uIce0", (float)((x - std::floor(x)) * ICE));
                giant_.set("uIce1", (float)((x + 0.5 - std::floor(x + 0.5)) * ICE));
                giant_.set("uIceEpoch0", (float)std::fmod(std::floor(x), 97.0) * 1.7f);
                giant_.set("uIceEpoch1", (float)std::fmod(std::floor(x + 0.5) + 0.5, 97.0) * 1.7f);
                giant_.set("uIceW", (float)(1.0 - std::abs((x - std::floor(x)) * 2.0 - 1.0)));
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
                giant_.set("uVortices", n);
                if (n) giant_.setArr("uVortexA", A, n), giant_.setArr("uVortexB", B, n);
                for (int k = 0; k < giants::PLUMES; k++) {
                    plumes[k] = vec4((float)w.plume[k].lat, (float)std::remainder(w.plume[k].lon, 2.0 * PI), w.plume[k].wake, w.plume[k].width);
                    Q[k] = vec2(w.plume[k].strength, w.plume[k].fresh);
                }
                giant_.setArr("uPlumeA", plumes, giants::PLUMES);
                glUniform2fv(giant_.loc("uPlumeB"), giants::PLUMES, &Q[0].x);
                for (int k = 0; k < 2 * giants::CYCLONES; k++) C[k] = w.cyclone[k / giants::CYCLONES][k % giants::CYCLONES];
                giant_.setArr("uCyclone", C, 2 * giants::CYCLONES);
                const int count[2] = {w.cyclones[0], w.cyclones[1]}, hexagon[2] = {w.hexagon[0], w.hexagon[1]};
                glUniform1iv(giant_.loc("uCyclones"), 2, count);
                glUniform1iv(giant_.loc("uHexagon"), 2, hexagon);
                glUniform1fv(giant_.loc("uHexTurn"), 2, w.hexTurn);
                giant_.set("uMurkTurn", w.murkTurn);
                giant_.set("uYears", w.belts);
                giant_.set("uDays", (float)std::fmod(simT / 86400.0, 4096.0));
                giant_.set("uSunZ", (float)(glm::inverse(b.orientation(simT)) * dvec3(lightDir)).z);
                giant_.set("uWallTime", (float)std::fmod(v.time, 3600.0));
            }
            planets_->setEclipses(giant_, sys, (int)i, simT);
            giant_.set("uNoise3D", 5);
            giant_.set("uHasRings", b.rings ? 1 : 0);
            giant_.set("uIceGiant", b.type == BodyType::IceGiant ? 1 : 0);
            giant_.set("uRingRadii", vec2((float)b.ringInner, (float)b.ringOuter));
            giant_.set("uPxAngle", (float)(2.0 * std::tan(v.fovY * 0.5) / v.height));
            r.noise3DMip().bind(5);
        } else {
            if (planets_ && planets_->wantsBody(b, px) && planets_->renderBody(r, v, sys, (int)i, simT, toF(lightDir), (float)(E * W_TO_SCENE), lightColor)) continue;
            rocky_.use();
            rocky_.set("uCenter", toF(rel));
            rocky_.set("uRadius", (float)b.radius);
            rocky_.set("uBodyRot", b.small ? rot * mat3(glm::scale(mat4(1.0f), b.shapeAxes)) : rot);
            rocky_.set("uLightDir", toF(lightDir));
            rocky_.set("uIrradiance", (float)(E * W_TO_SCENE));
            rocky_.set("uLightColor", lightColor);
            rocky_.set("uRock", b.surf.rockColor);
            rocky_.set("uRock2", b.surf.rockColor2);
            rocky_.set("uLiquid", b.surf.liquid == 3 ? vec3(1.0f, 0.4f, 0.1f) : b.surf.liquidColor);
            rocky_.set("uWater", b.surf.waterFraction);
            rocky_.set("uSeed", (float)(b.surf.seed % 1000) * 0.0137f);
            rocky_.set("uNoise3D", 5);
            r.noise3D().bind(5);
        }
        glBindVertexArray(sphereVao_);
        glDrawElements(GL_TRIANGLES, sphereIndexCount_, GL_UNSIGNED_INT, nullptr);
    }
    glBindVertexArray(0);
    glDisable(GL_CULL_FACE);
    // (Close to a world its ground or its night side decides, moon in the sky or not.)
    subject *= 1.0 - smoothstepd(60.0, 140.0, largest);
    if (cidx < 0 && subject > 0.0 && subjectE > 0.0) {
        r.subjectWeight = subject;
        // Mostly for the light that falls on it, partly for how bright it is.
        r.subjectExposure = std::exp(0.78 * std::log(1.2 * PI / subjectE) + 0.22 * std::log(0.3 * PI / (std::max(subjectAlbedo, 0.02) * subjectE)));
    }

    if (cidx >= 0) {
        compact_->render(r, v, w, starGain);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_GREATER);
    }

    // Rings: translucent, depth tested against bodies.
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (!b.alive || !b.rings) continue;
        dvec3 rel = sys.bodyPos((int)i) - v.camPos;
        double px = b.ringOuter / glm::length(rel) / pxAngle;
        if (px < 1.5) continue;
        dvec3 lightDir(0, 0, 1);
        double E = sys.irradiance(b.pos, &lightDir);
        ring_.use();
        ring_.set("uCenter", toF(rel));
        ring_.set("uAxis", mat3(glm::mat3_cast(b.axisFrame)));
        ring_.set("uInner", (float)b.ringInner);
        ring_.set("uOuter", (float)b.ringOuter);
        ring_.set("uPlanetR", (float)b.radius);
        ring_.set("uSunDir", toF(lightDir));
        ring_.set("uIrr", (float)(E * W_TO_SCENE));
        ring_.set("uSunColor", blackbodyColor(sys.bodies[0].temperature));
        ring_.set("uRingColor", b.ringColor);
        ring_.set("uSeed", (float)(b.ringSeed % 1000) * 0.0131f);
        ring_.set("uNoise3D", 5);
        r.noise3D().bind(5);
        glBindVertexArray(ringVao_);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, ringVerts_);
    }
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);

    // Additive overlays: depth-tested but not written.
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);

    if (!points.empty()) {
        point_.use();
        point_.set("uGain", 1.0f);
        glBindBuffer(GL_ARRAY_BUFFER, pointVbo_);
        glBufferData(GL_ARRAY_BUFFER, points.size() * sizeof(PointV), points.data(), GL_STREAM_DRAW);
        glBindVertexArray(pointVao_);
        glDrawArrays(GL_POINTS, 0, (GLsizei)points.size());
    }

    gpuProfile("bodies");
    small_->renderComets(r, v, w, *this, starGain);
    gpuProfile("comets");

    // Orbits
    if (showOrbits) {
        std::vector<float> verts;
        struct Draw { int first, count; vec4 color; };
        std::vector<Draw> draws;
        const int SEG = 384;
        // Out of the way down on a surface and in low orbit.
        float nearFade = 1.0f;
        for (size_t i = 0; i < sys.bodies.size(); i++) {
            const Body& b = sys.bodies[i];
            if (!b.alive || b.type == BodyType::Star || (b.small && glm::length(sys.bodyPos((int)i) - v.camPos) > b.radius * 10.0)) continue;
            double alt = glm::length(sys.bodyPos((int)i) - v.camPos) / b.radius - 1.0;
            nearFade = std::min(nearFade, (float)smoothstepd(0.15, 0.8, alt));
        }
        // (Nor straight lines where space is visibly curved.)
        if (cidx >= 0) {
            double M = G * sys.bodies[cidx].mass / (C * C);
            nearFade *= (float)smoothstepd(3.0e4, 3.0e5, glm::length(sys.bodyPos(cidx) - v.camPos) / M);
        }
        for (size_t i = 0; i < sys.bodies.size(); i++) {
            const Body& b = sys.bodies[i];
            if (!b.alive || (b.type == BodyType::Star && i == 0)) continue;
            // Of the small ones that would be a tangle: only the one selected, comets on a visit,
            // and the moons of a planet close by.
            bool visiting = false;
            if (b.small && (int)i != selectedBody) {
                visiting = b.type == BodyType::Comet && cometActivity(sys.irradiance(b.pos)) > 0.02;
                bool moon = b.level == 2 && b.parent >= 0 && glm::length(sys.bodyPos(b.parent) - v.camPos) < b.sma * 6.0;
                if (!visiting && !moon) continue;
            }
            double a, e;
            dvec3 peri, nrm;
            if (!sys.osculating((int)i, a, e, peri, nrm)) continue;
            dvec3 center;
            if (b.parent >= 0) center = sys.bodyPos(b.parent) - v.camPos;
            else {
                dvec3 c(0);
                double M = 0;
                for (int k : sys.stars()) c += sys.bodies[k].pos * sys.bodies[k].mass, M += sys.bodies[k].mass;
                center = (sys.origin + c / M) - v.camPos;
            }
            double dist = std::max(glm::length(center) - a, a * 0.05);
            double orbitPx = a / dist / pxAngle;
            float fade = (float)std::clamp((orbitPx - 8.0) / 30.0, 0.0, 1.0) * nearFade;
            if (fade <= 0.0f) continue;
            dvec3 q = glm::cross(nrm, peri);
            double p = a * (1.0 - e * e);
            Draw dr{(int)(verts.size() / 4), SEG + 1, vec4(0)};
            // Points crowd towards the body (so the line really passes through it
            // even seen from close by), and the line fades out around it.
            dvec3 bodyRel = sys.bodyPos((int)i) - v.camPos;
            double thB = std::atan2(glm::dot(bodyRel - center, q), glm::dot(bodyRel - center, peri));
            for (int k = 0; k <= SEG; k++) {
                double u = 2.0 * k / SEG - 1.0;
                double th = thB + PI * u * (0.02 + 0.98 * u * u);
                double rr = p / (1.0 + e * std::cos(th));
                dvec3 pt = center + (peri * std::cos(th) + q * std::sin(th)) * rr;
                vec3 f = toF(pt);
                verts.insert(verts.end(), {f.x, f.y, f.z, (float)smoothstepd(2.0, 12.0, glm::length(pt - bodyRel) / b.radius)});
            }
            bool sel = (int)i == selectedBody;
            vec3 col = sel ? vec3(1.0f, 0.85f, 0.3f) : b.type == BodyType::Comet ? vec3(0.3f, 0.75f, 0.65f) : b.small ? vec3(0.55f, 0.48f, 0.38f) : (b.level <= 1 ? vec3(0.35f, 0.6f, 1.0f) : vec3(0.6f, 0.6f, 0.65f));
            dr.color = vec4(col, orbitAlpha * fade * (sel ? 1.6f : b.small ? 0.6f : 1.0f));
            draws.push_back(dr);
        }
        if (!draws.empty()) {
            orbit_.use();
            glBindBuffer(GL_ARRAY_BUFFER, orbitVbo_);
            glBufferData(GL_ARRAY_BUFFER, verts.size() * 4, verts.data(), GL_STREAM_DRAW);
            glBindVertexArray(orbitVao_);
            for (auto& d : draws) {
                orbit_.set("uColor", d.color);
                glDrawArrays(GL_LINE_STRIP, d.first, d.count);
            }
        }
    }

    // Star glare
    glare_.use();
    glBindVertexArray(r.fullscreenVao());
    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (!b.alive || b.type != BodyType::Star || b.luminosity <= 0) continue;
        if (cidx >= 0 && (int)i != cidx && compact_->behind(w, v, (int)i)) continue;
        dvec3 rel = sys.bodyPos((int)i) - v.camPos;
        double d = glm::length(rel);
        double flux = b.luminosity / (4.0 * PI * d * d) * W_TO_SCENE;
        double val = flux * r.exposure() / v.pixelSolidAngle;
        if (val < 0.05) continue;
        double size = std::clamp(0.012 * std::pow(val, 0.25), 0.01, 1.2);
        double angR = b.radius / d;
        // The bright part of a disk is a few times the innermost orbit across; once
        // it is clearly resolved it needs no glare to stand for it.
        if (b.diskOuter > 0) angR = std::min(b.diskInner * 12.0, b.diskOuter) / d;
        if ((int)i == cidx && angR / pxAngle > 12.0) continue;
        double tanHalf = std::tan(v.fovY * 0.5);
        size = std::max(size, angR / tanHalf * 4.0);
        glare_.set("uCenter", toF(rel));
        glare_.set("uSizeNdc", (float)size);
        vec3 col = blackbodyColor(b.temperature) * (float)(std::min(val * 0.02, 3.0) * lerpd(1.0, 0.12, smoothstepd(12.0, 60.0, angR / pxAngle)));
        col /= glm::mix(vec3(1.0f), r.whiteBalance, 0.6f); // the glow keeps most of the star's colour
        glare_.set("uColor", col);
        glare_.set("uCore", 0.08f);
        double discPx = angR / pxAngle;
        float resolved = (float)smoothstepd(12.0, 60.0, discPx);
        glare_.set("uDisc", (float)(angR / tanHalf / size) * resolved);
        glare_.set("uSpikes", 1.0f - resolved);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

void SystemRenderer::renderPost(Renderer& r, const FrameView& v, World& w) {
    if (!w.system || !planets_) return;
    planets_->renderAtmospheres(r, v, *w.system, w.simTime);
    planets_->renderPrecipitation(r, v, *w.system, w.simTime);
    planets_->renderLightning(r, v, *w.system, w.simTime);
}
