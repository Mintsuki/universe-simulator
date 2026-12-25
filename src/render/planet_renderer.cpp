#include "render/planet_renderer.h"
#include "render/system_renderer.h"
#include "core/jobs.h"
#include "core/log.h"
#include "core/rng.h"
#include "planet/weather.h"
#include <array>
#include <map>
#include <sstream>
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <stb/stb_image_write.h>

using namespace units;

bool PlanetRenderer::init(Renderer& r) {
    bool ok = true;
    ok &= gen_.loadCompute("planet/terrain_gen.comp");
    ok &= shade_.loadCompute("planet/terrain_shade.comp");
    ok &= terrain_.loadGraphics("planet/terrain.vert", "planet/terrain.frag");
    ok &= lutGen_.loadCompute("planet/atmo_lut.comp");
    ok &= atmo_.loadGraphics("post/fullscreen.vert", "planet/atmosphere.frag");
    ok &= cloudGen_.loadCompute("planet/cloud_gen.comp");
    ok &= cloudVol_.loadGraphics("post/fullscreen.vert", "planet/clouds_volume.frag");
    ok &= cloudResolve_.loadGraphics("post/fullscreen.vert", "planet/cloud_resolve.frag");
    ok &= cloudNoiseGen_.loadCompute("planet/cloud_noise.comp");
    ok &= probe_.loadCompute("planet/weather_probe.comp");
    ok &= oro_.loadCompute("planet/orography.comp");
    ok &= stormMap_.loadCompute("planet/storm.comp");
    ok &= precip_.loadGraphics("planet/precip.vert", "planet/precip.frag");
    ok &= bolt_.loadGraphics("planet/bolt.vert", "planet/bolt.frag");
    ok &= haze_.loadCompute("planet/haze_grid.comp");
    ok &= splash_.loadGraphics("planet/splash.vert", "planet/splash.frag");
    ok &= depth_.loadGraphics("planet/terrain_depth.vert", "planet/terrain_depth.frag");
    ok &= cloudShadow_.loadCompute("planet/cloud_shadow.comp");
    ok &= cloudGrid_.loadCompute("planet/cloud_grid.comp");
    ok &= cloudLight_.loadCompute("planet/cloud_light.comp");
    ok &= cloudReach_.loadCompute("planet/cloud_reach.comp");
    ok &= highGrid_.loadCompute("planet/high_grid.comp");
    shadowTex_.create2DArray(SHADOW_SIZE, SHADOW_SIZE, CASCADES, GL_DEPTH_COMPONENT32F);
    shadowTex_.filter(GL_NEAREST, GL_NEAREST);
    shadowTex_.wrap(GL_CLAMP_TO_EDGE);
    for (int c = 0; c < CASCADES; c++) {
        shadowFbo_[c].create();
        shadowFbo_[c].attach(GL_DEPTH_ATTACHMENT, shadowTex_, 0, c);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        ok &= shadowFbo_[c].complete();
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glGenBuffers(1, &shadowInst_);
    cloudShadowTex_.create2DArray(CLOUD_SHADOW_SIZE, CLOUD_SHADOW_SIZE, 2, GL_RG16F);
    cloudShadowTex_.filter(GL_LINEAR, GL_LINEAR);
    cloudShadowTex_.wrap(GL_CLAMP_TO_EDGE);

    poolP_.create2DArray(65, 65, POOL, GL_RGBA32F);
    poolW_.create2DArray(65, 65, POOL, GL_RG32F); // water level, surface class
    poolN_.create2DArray(65, 65, POOL, GL_RGBA8_SNORM);
    poolM_.create2DArray(65, 65, POOL, GL_RGBA8);
    poolM2_.create2DArray(65, 65, POOL, GL_RGBA8);
    // Each in-flight chunk gets its own scratch layer so consecutive dispatches
    // never overwrite data another dispatch is still reading.
    for (auto& s : scratch_) {
        s.create2DArray(67, 67, SCRATCH_LAYERS, GL_RGBA32F);
        s.filter(GL_NEAREST, GL_NEAREST);
    }
    owner_.assign(POOL, nullptr);
    for (int i = POOL - 1; i >= 0; i--) free_.push_back(i);

    // Shared chunk grid: 65x65 vertices (one per texel) plus a skirt ring.
    std::vector<float> v;
    std::vector<uint16_t> idx;
    const int G = 65;
    for (int y = 0; y < G; y++)
        for (int x = 0; x < G; x++) v.insert(v.end(), {(float)x, (float)y, 0.0f});
    for (int y = 0; y < G - 1; y++)
        for (int x = 0; x < G - 1; x++) {
            uint16_t a = (uint16_t)(y * G + x), b = a + 1, c = (uint16_t)(a + G), d = c + 1;
            idx.insert(idx.end(), {a, b, d, a, d, c});
        }
    std::vector<int> perim;
    for (int x = 0; x < G; x++) perim.push_back(x);
    for (int y = 1; y < G; y++) perim.push_back(y * G + G - 1);
    for (int x = G - 2; x >= 0; x--) perim.push_back((G - 1) * G + x);
    for (int y = G - 2; y >= 0; y--) perim.push_back(y * G);
    uint16_t skirtBase = (uint16_t)(v.size() / 3);
    for (int p : perim) v.insert(v.end(), {(float)(p % G), (float)(p / G), 1.0f});
    for (size_t i = 0; i + 1 < perim.size(); i++) {
        uint16_t e0 = (uint16_t)perim[i], e1 = (uint16_t)perim[i + 1];
        uint16_t s0 = (uint16_t)(skirtBase + i), s1 = (uint16_t)(skirtBase + i + 1);
        idx.insert(idx.end(), {e0, s0, s1, e0, s1, e1});
    }
    glGenVertexArrays(1, &gridVao_);
    glGenBuffers(1, &gridVbo_);
    glGenBuffers(1, &gridIbo_);
    glBindVertexArray(gridVao_);
    glBindBuffer(GL_ARRAY_BUFFER, gridVbo_);
    glBufferData(GL_ARRAY_BUFFER, v.size() * 4, v.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (void*)0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gridIbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * 2, idx.data(), GL_STATIC_DRAW);
    glBindVertexArray(0);
    gridIndexCount_ = (int)idx.size();
    glGenBuffers(SCRATCH_LAYERS, riverSsbos_);
    glGenBuffers(1, &instSsbo_);
    for (GLuint b : riverSsbos_) {
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, b);
        glBufferData(GL_SHADER_STORAGE_BUFFER, 48 * 16, nullptr, GL_DYNAMIC_DRAW);
    }
    return ok;
}

void PlanetRenderer::reload() {
    gen_.reload();
    shade_.reload();
    terrain_.reload();
    lutGen_.reload();
    atmo_.reload();
    cloudGen_.reload();
    cloudVol_.reload();
    cloudResolve_.reload();
    cloudNoiseGen_.reload();
    probe_.reload();
    oro_.reload();
    stormMap_.reload();
    precip_.reload();
    bolt_.reload();
    splash_.reload();
    haze_.reload();
    depth_.reload();
    cloudShadow_.reload();
    cloudGrid_.reload();
    cloudLight_.reload();
    cloudReach_.reload();
    highGrid_.reload();
    for (auto& c : cascades_) c.valid = false;
    cloudNoiseReady_ = false;
    // Regenerate all terrain with the new shaders.
    for (auto& [id, pg] : planets_) {
        for (auto& root : pg->roots)
            if (root) {
                std::function<void(TerrainNode*)> drop = [&](TerrainNode* n) {
                    if (n->layer >= 0) {
                        owner_[n->layer] = nullptr;
                        free_.push_back(n->layer);
                        n->layer = -1;
                    }
                    for (auto& c : n->child)
                        if (c) drop(c.get());
                };
                drop(root.get());
            }
        pg->cloudsReady = false;
        pg->cloudFirst = 0;
        pg->lutReady = false;
    }
}

size_t PlanetRenderer::pendingMacros() const {
    size_t n = 0;
    for (auto& [id, pg] : planets_)
        if (pg->job) n++;
    return n;
}

PlanetGpu& PlanetRenderer::get(const Body& b) {
    auto it = planets_.find(b.id);
    if (it != planets_.end()) return *it->second;
    auto pg = std::make_unique<PlanetGpu>();
    pg->id = b.id;
    pg->body = b;
    auto& ref = *pg;
    planets_[b.id] = std::move(pg);
    return ref;
}

void PlanetRenderer::startMacro(PlanetGpu& pg, const Body& b) {
    auto job = std::make_shared<MacroJob>();
    pg.job = job;
    activeJobs_++;
    Body copy = b;
    JobSystem::get().submit([job, copy]() {
        job->result = generatePlanetMacro(copy, &job->cancel);
        job->done = true;
    }, 1);
}

void PlanetRenderer::scheduleMacros() {
    // Collect finished jobs.
    for (auto& [id, pg] : planets_) {
        if (pg->job && pg->job->done) {
            pg->macro = pg->job->result;
            pg->job.reset();
            activeJobs_--;
            if (pg->macro) upload(*pg);
        }
    }
    // Start the most important pending ones (largest on screen).
    // (Small bodies are quickly done, and need not wait for two planets to finish.)
    while (activeJobs_ < 4) {
        PlanetGpu* best = nullptr;
        for (auto& [id, pg] : planets_) {
            if (pg->macro || pg->job || !isRocky(pg->body.type)) continue;
            if (frame_ - pg->lastFrame > 2) continue;
            if (activeJobs_ >= 2 && !pg->body.small) continue;
            if (!best || pg->priority > best->priority) best = pg.get();
        }
        if (!best) break;
        startMacro(*best, best->body);
    }
    // Forget planets not seen for a while (another system).
    for (auto it = planets_.begin(); it != planets_.end();) {
        PlanetGpu& pg = *it->second;
        if (frame_ - pg.lastFrame > 900 && !pg.job) {
            for (auto& root : pg.roots)
                if (root) freeNode(root.get());
            it = planets_.erase(it);
        } else ++it;
    }
}

void PlanetRenderer::upload(PlanetGpu& pg) {
    PlanetMacro& m = *pg.macro;
    pg.macro0.create2DArray(m.S, m.S, 6, GL_RGBA32F);
    pg.macro0.filter(GL_NEAREST, GL_NEAREST);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, m.S, m.S, 6, GL_RGBA, GL_FLOAT, m.d0.data());
    pg.macro1.create2DArray(m.S, m.S, 6, GL_RGBA16F);
    pg.macro1.filter(GL_NEAREST, GL_NEAREST);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, m.S, m.S, 6, GL_RGBA, GL_FLOAT, m.d1.data());
    pg.macro2.create2DArray(m.S, m.S, 6, GL_RGBA16F);
    pg.macro2.filter(GL_NEAREST, GL_NEAREST);
    if (m.d2.empty()) m.d2.assign(m.d0.size(), 0.0f);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, m.S, m.S, 6, GL_RGBA, GL_FLOAT, m.d2.data());
    {
        const int E = PlanetMacro::ELEV_N;
        pg.elevCube.createCube(E, GL_R16F);
        for (int f = 0; f < 6; f++)
            glTexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, 0, 0, E, E, GL_RED, GL_FLOAT, m.elevCube.data() + (size_t)f * E * E);
        pg.reliefCube.createCube(E, GL_RGBA16F);
        for (int f = 0; f < 6; f++)
            glTexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, 0, 0, E, E, GL_RGBA, GL_FLOAT, m.reliefCube.data() + (size_t)f * E * E);
        pg.seaCube.createCube(E, GL_RG16F);
        for (int f = 0; f < 6; f++)
            glTexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, 0, 0, E, E, GL_RG, GL_FLOAT, m.seaCube.data() + (size_t)f * E * E);
        pg.seasonTime = -1e30;
        pg.cloudsReady = false; // (made before the land was known)
        pg.cloudFirst = 0;
    }
    for (int f = 0; f < 6; f++) {
        auto n = std::make_unique<TerrainNode>();
        n->face = f;
        n->a0 = -1;
        n->b0 = -1;
        n->size = 2;
        n->dir0 = cubeToSphere(f, 0, 0);
        n->angRadius = std::acos(glm::dot(cubeToSphere(f, 1, 1), n->dir0));
        // The macro range plus room for volcanoes and tablelands on top of it.
        n->hCenter = (m.minH + m.maxH) * 0.5f;
        n->hRange = (m.maxH - m.minH) * 0.5f + 2000.0f + m.shape.mountainHeight * 2.4f;
        if (m.shape.craterDensity > 0.0f) n->hRange += 0.15f * m.shape.radius * std::exp2(-(float)sh::craterStart(m.shape));
        pg.roots[f] = std::move(n);
    }
    pg.uploaded = true;
}

void PlanetRenderer::makeChildren(TerrainNode* n, const PlanetMacro* m, double R) {
    for (int i = 0; i < 4; i++) {
        auto c = std::make_unique<TerrainNode>();
        int cx = i & 1, cy = i >> 1;
        c->face = n->face;
        c->level = n->level + 1;
        c->x = n->x * 2 + cx;
        c->y = n->y * 2 + cy;
        c->size = n->size * 0.5;
        c->a0 = n->a0 + cx * c->size;
        c->b0 = n->b0 + cy * c->size;
        c->dir0 = cubeToSphere(c->face, c->a0 + c->size * 0.5, c->b0 + c->size * 0.5);
        double ar = 0;
        for (int k = 0; k < 4; k++) {
            dvec3 cd = cubeToSphere(c->face, c->a0 + (k & 1) * c->size, c->b0 + (k >> 1) * c->size);
            ar = std::max(ar, std::acos(std::clamp(glm::dot(cd, c->dir0), -1.0, 1.0)));
        }
        c->angRadius = ar;
        c->parent = n;
        // Height bounds from the CPU terrain function at the centre plus a
        // relief allowance that shrinks with the chunk size.
        double arc = ar * 2.0 * R;
        if (m) {
            double water;
            double h = m->height(c->dir0, &water, 0.0f, 99, false);
            c->hCenter = (float)std::max(h, water);
            // Generous enough for cliffs and volcano flanks within the chunk.
            c->hRange = (float)std::clamp(arc * 0.5 + 60.0, 80.0, (double)(m->maxH - m->minH) + 2000.0 + m->shape.mountainHeight * 2.4);
        }
        n->child[i] = std::move(c);
    }
}

void PlanetRenderer::freeNode(TerrainNode* n) {
    if (n->layer >= 0) {
        owner_[n->layer] = nullptr;
        free_.push_back(n->layer);
        n->layer = -1;
    }
    for (auto& c : n->child)
        if (c) freeNode(c.get());
}

int PlanetRenderer::allocLayer(TerrainNode* n) {
    if (free_.empty()) {
        // Evict the least recently used chunk that was not drawn this frame.
        int best = -1;
        uint32_t oldest = UINT32_MAX;
        for (int i = 0; i < POOL; i++) {
            TerrainNode* o = owner_[i];
            if (!o || o->lastUsed + 1 >= frame_) continue;
            if (o->level == 0) continue; // keep roots
            if (o->lastUsed < oldest) {
                oldest = o->lastUsed;
                best = i;
            }
        }
        if (best < 0) {
            static uint32_t lastLog = 0;
            if (frame_ - lastLog > 120) {
                lastLog = frame_;
                int recent = 0, roots = 0;
                for (auto* o : owner_)
                    if (o) {
                        if (o->level == 0) roots++;
                        else if (o->lastUsed + 1 >= frame_) recent++;
                    }
                LOGW("chunk pool exhausted: %d recently used, %d roots", recent, roots);
            }
            return -1;
        }
        owner_[best]->layer = -1;
        owner_[best] = nullptr;
        free_.push_back(best);
    }
    int l = free_.back();
    free_.pop_back();
    owner_[l] = n;
    n->layer = l;
    return l;
}

void PlanetRenderer::generate(Renderer& r, PlanetGpu& pg, const Body& b, TerrainNode* n) {
    if (allocLayer(n) < 0) return;
    n->lastUsed = frame_; // protect from eviction until it has had a chance to be drawn
    const PlanetMacro& m = *pg.macro;
    const CubeFace& cf = cubeFace(n->face);
    double R = b.radius;
    double arc = n->size * 0.25 * PI * R;
    double texelM = arc / 64.0;
    int kEnd = std::min(planetMaxOctave(R) + 1, (int)std::floor(std::log2(R / (2.0 * texelM))) + 1);
    kEnd = std::clamp(kEnd, m.kMacro, sh::NOCT);

    vec3 off9[9];
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++) {
            dvec3 d = cubeToSphere(n->face, n->a0 + n->size * i * 0.5, n->b0 + n->size * j * 0.5);
            off9[j * 3 + i] = vec3(d - n->dir0);
        }
    sh::OctaveSet oct;
    sh::computeOctaves(n->dir0, oct);

    std::vector<GpuRiverSeg> rivers;
    if (m.hydrology && !getenv("NO_RIVERS")) m.chunkRivers(n->face, n->a0, n->a0 + n->size, n->b0, n->b0 + n->size, texelM, n->dir0, R, rivers);
    GLuint rbuf = riverSsbos_[scratchNext_];
    if (!rivers.empty()) {
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, rbuf);
        glBufferData(GL_SHADER_STORAGE_BUFFER, rivers.size() * sizeof(GpuRiverSeg), rivers.data(), GL_DYNAMIC_DRAW);
    }
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, rbuf);

    gen_.use();
    gen_.set("uFace", n->face);
    gen_.set("uA0", vec2((float)n->a0, (float)n->b0));
    gen_.set("uSize", (float)n->size);
    gen_.set("uDir0", vec3(n->dir0));
    gen_.setArr("uOff9", off9, 9);
    gen_.set("uLagrange", n->level >= 6 ? 1 : 0);
    vec3 faces[18];
    for (int f = 0; f < 6; f++) faces[f * 3] = vec3(cubeFace(f).n), faces[f * 3 + 1] = vec3(cubeFace(f).t), faces[f * 3 + 2] = vec3(cubeFace(f).b);
    gen_.setArr("uFaces", faces, 18);
    gen_.set("uFaceN", vec3(cf.n));
    gen_.set("uFaceT", vec3(cf.t));
    gen_.set("uFaceB", vec3(cf.b));
    glUniform3fv(gen_.loc("uOctBase"), sh::NOCT, &oct.base[0].x);
    glUniform3fv(gen_.loc("uOctFrac"), sh::NOCT, &oct.frac[0].x);
    mat3 rots[3] = {sh::octaveRotation(0), sh::octaveRotation(1), sh::octaveRotation(2)};
    glUniformMatrix3fv(gen_.loc("uOctRot"), 3, GL_FALSE, &rots[0][0][0]);
    gen_.set("uKEnd", kEnd);
    gen_.set("uRadius", (float)R);
    gen_.set("uMountainHeight", m.shape.mountainHeight);
    gen_.set("uCraterDensity", m.shape.craterDensity);
    gen_.set("uVolcanism", m.shape.volcanism);
    gen_.set("uSeed", (float)(m.shape.seed % 289u));
    gen_.set("uType", m.shape.type);
    gen_.set("uKMacro", m.kMacro);
    gen_.set("uHills", m.shape.hills);
    gen_.set("uPlateaus", m.shape.plateaus);
    gen_.set("uTerraces", m.shape.terraces);
    gen_.set("uVolcanoes", m.shape.volcanoes);
    gen_.set("uGeoDebug", getenv("GEO_DEBUG") ? atoi(getenv("GEO_DEBUG")) : 0);
    gen_.set("uLiquid", b.surf.liquid != 0 && b.surf.waterFraction > 0 ? b.surf.liquid : 0);
    gen_.set("uMacro0", 0);
    gen_.set("uMacro1", 1);
    gen_.set("uMacro2", 2);
    pg.macro0.bind(0);
    pg.macro1.bind(1);
    pg.macro2.bind(2);
    gen_.set("uMacroN", m.N);
    gen_.set("uRiverCount", (int)rivers.size());
    gen_.set("uTexelM", (float)texelM);
    gen_.set("uGenDebug", getenv("GEN_DEBUG") ? atoi(getenv("GEN_DEBUG")) : 0);
    int sl = scratchNext_;
    scratchNext_ = (scratchNext_ + 1) % SCRATCH_LAYERS;
    for (int i = 0; i < 3; i++) glBindImageTexture(i, scratch_[i].id, 0, GL_FALSE, sl, GL_WRITE_ONLY, GL_RGBA32F);
    glDispatchCompute(9, 9, 1);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

    shade_.use();
    shade_.set("uLayer", n->layer);
    shade_.set("uDir0", vec3(n->dir0));
    shade_.set("uRadius", (float)R);
    shade_.set("uNoLift", getenv("NO_LIFT") ? 1 : 0);
    shade_.set("uType", m.shape.type);
    for (int i = 0; i < 3; i++) glBindImageTexture(i, scratch_[i].id, 0, GL_FALSE, sl, GL_READ_ONLY, GL_RGBA32F);
    glBindImageTexture(3, poolP_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA32F);
    glBindImageTexture(4, poolW_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RG32F);
    glBindImageTexture(5, poolN_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA8_SNORM);
    glBindImageTexture(6, poolM_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA8);
    glBindImageTexture(7, poolM2_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA8);
    glDispatchCompute(9, 9, 1);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
    if (getenv("GEN_FINISH")) glFinish();
    chunksGenerated++;
    events |= 1024;
}

// Whether the camera is near enough for the clouds to have a height (see cloudSheet() in cloud_type.glsl).
bool PlanetRenderer::cloudsAreVolumes(const PlanetGpu& pg, const Body& b, double camR, double pxAngle) const {
    return b.atm.clouds && pg.cloudsReady && !b.atm.opaqueDeck && isRocky(b.type) && pg.macro && pg.uploaded && camR < b.radius + 3200.0 / pxAngle && !getenv("NO_CLOUDS") && !getenv("FLAT_CLOUDS");
}

void PlanetRenderer::setAtmoUniforms(Shader& s, const Body& b) {
    const Atmosphere& a = b.atm;
    s.set("uAtmR", (float)b.radius);
    s.set("uAtmTop", (float)(b.radius + a.height));
    s.set("uBetaR", a.rayleigh);
    s.set("uBetaM", a.mie);
    s.set("uBetaMA", a.mieAbsorb);
    s.set("uBetaO", a.ozone);
    s.set("uHR", (float)a.scaleHeightR);
    s.set("uHM", (float)a.scaleHeightM);
    s.set("uMieG", a.mieG);
    s.set("uHasAtm", a.present ? 1 : 0);
}

void PlanetRenderer::ensureLut(PlanetGpu& pg, const Body& b) {
    if (pg.lutReady || !b.atm.present) return;
    pg.lut.create2D(256, 64, GL_RGBA16F);
    lutGen_.use();
    setAtmoUniforms(lutGen_, b);
    lutGen_.set("uFineHaze", b.atm.fineHaze);
    glBindImageTexture(0, pg.lut.id, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    glDispatchCompute(32, 8, 1);
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    pg.lutReady = true;
}

void PlanetRenderer::updateClouds(Renderer& r, PlanetGpu& pg, const Body& b, double simTime, bool full) {
    if (!b.atm.clouds) return;
    const int SIZE = 1024;
    auto renderFace = [&](Texture& tex, Texture& high, int face, double t) {
        cloudGen_.use();
        cloudGen_.set("uSize", SIZE);
        cloudGen_.set("uTime", (float)std::fmod(t, 1.0e7));
        cloudGen_.set("uCover", b.atm.cloudCover);
        cloudGen_.set("uStorm", b.atm.stormFrequency);
        cloudGen_.set("uSeed", (float)(b.surf.seed % 977) * 0.37f);
        cloudGen_.set("uOpaque", b.atm.opaqueDeck ? 1 : 0);
        cloudGen_.set("uWorld", b.type == BodyType::Desert ? (b.surf.meanTempC < 40.0f ? 1 : 2) : b.type == BodyType::Titan ? 3 : 0);
        cloudGen_.set("uNoise3D", 5);
        cloudGen_.set("uFace", face);
        // Storms, epoch blend, land and seas.
        double ea, eb, wa, fa, fb;
        weather::epochs(t, ea, eb, wa, fa, fb);
        setAirUniforms(cloudGen_, pg, b, t);
        if (b.atm.opaqueDeck) {
            // A closed deck: how far its winds have carried it round, and clocks for what changes in it
            // over days (the great wave) and hours (the cells the sun stirs up).
            cloudGen_.set("uDeckTurn", (float)std::fmod(t * 1.5e-5 * b.atm.windSpeed, 2.0 * PI));
            cloudGen_.set("uDeckSlow", (float)std::fmod(t / (12.0 * 86400.0), 4096.0));
            cloudGen_.set("uDeckFast", (float)std::fmod(t / 14400.0, 4096.0));
            cloudGen_.set("uDeckVortex", (float)std::fmod(t / (2.5 * 86400.0), 1.0) * (float)(2.0 * PI));
            cloudGen_.set("uDeckSun", vec3(pg.sunB));
        }
        cloudGen_.set("uEpochA", (float)std::fmod(ea, 64.0));
        cloudGen_.set("uEpochB", (float)std::fmod(eb, 64.0));
        cloudGen_.set("uBandShift", (float)std::clamp(0.4 * pg.season.airDecl, -0.2, 0.2));
        r.noise3D().bind(5);
        glBindImageTexture(0, tex.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA8);
        glBindImageTexture(1, high.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA8);
        glDispatchCompute(SIZE / 8, SIZE / 8, 1);
    };
    if (!pg.cloudsReady) {
        // (A face a frame here as well: all at once would hold up the picture for half a second.)
        if (pg.cloudFirst == 0) {
            for (auto& t : pg.clouds) t.createCube(SIZE, GL_RGBA8, 11);
            for (auto& t : pg.high) t.createCube(SIZE, GL_RGBA8, 11);
            pg.cloudTime = simTime;
        }
        renderFace(pg.clouds[pg.cloudFront], pg.high[pg.cloudFront], pg.cloudFirst, pg.cloudTime);
        if (++pg.cloudFirst < 6) return;
        pg.cloudFirst = 0;
        glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);
        pg.high[pg.cloudFront].bind(6);
        glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
        pg.clouds[pg.cloudFront].bind(6);
        glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
        pg.cloudsReady = true;
        pg.cloudFace = 6;
        if (const char* dir = getenv("CLOUD_DUMP")) {
            glMemoryBarrier(GL_ALL_BARRIER_BITS);
            std::vector<uint8_t> px((size_t)SIZE * SIZE * 4);
            pg.clouds[pg.cloudFront].bind(0);
            for (int f = 0; f < 6; f++) {
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glGetTexImage(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                for (size_t i = 3; i < px.size(); i += 4) px[i] = 255; // (rgb: cover, type, rain)
                std::string path = std::string(dir) + "/cloud_" + std::to_string(f) + ".png";
                stbi_write_png(path.c_str(), SIZE, SIZE, 4, px.data(), SIZE * 4);
            }
        }
        pg.nextValid = pg.backValid = false;
        pg.cloudLeap = false;
        pg.cloudBuildTime = simTime + 900.0;
        pg.cloudFace = 0;
    } else {
        // How far apart the maps are: a quarter of an hour, more when time flies.
        double step = simTime - pg.cloudSeen, dir = step < 0.0 ? -1.0 : 1.0, gap = std::max(900.0, std::abs(step) * 16.0);
        if (pg.cloudFace < 6) {
            // Go on with the one being built; all its faces share one time.
            renderFace(pg.clouds[pg.cloudBack], pg.high[pg.cloudBack], pg.cloudFace, pg.cloudBuildTime);
            if (++pg.cloudFace == 6) {
                glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);
                pg.high[pg.cloudBack].bind(6);
                glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
                pg.clouds[pg.cloudBack].bind(6);
                glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
                pg.backValid = true;
            }
        } else if (!pg.backValid) {
            // Time has leapt away from what the maps cover: start afresh from now.
            double from = std::min(pg.cloudTime, pg.nextValid ? pg.nextTime : pg.cloudTime), to = std::max(pg.cloudTime, pg.nextValid ? pg.nextTime : pg.cloudTime);
            pg.cloudLeap = simTime < from - 2.0 * gap || simTime > to + 2.0 * gap;
            pg.cloudBuildTime = pg.cloudLeap ? simTime : (pg.nextValid ? pg.nextTime : pg.cloudTime) + dir * gap;
            pg.cloudFace = 0;
        }
        if (pg.backValid) {
            if (pg.cloudLeap) {
                std::swap(pg.cloudFront, pg.cloudBack);
                pg.cloudTime = pg.cloudBuildTime;
                pg.nextValid = pg.backValid = pg.cloudLeap = false;
                cloudPrev_ = CloudHistory(); // (other clouds: nothing to remember of the old ones)
                events |= 512;
            } else if (!pg.nextValid) {
                std::swap(pg.cloudNext, pg.cloudBack);
                pg.nextTime = pg.cloudBuildTime;
                pg.nextValid = true;
                pg.backValid = false;
            } else if ((simTime - pg.nextTime) * (pg.nextTime - pg.cloudTime) >= 0.0) {
                // Past the next one: it becomes the last, and the new one the next.
                int old = pg.cloudFront;
                pg.cloudFront = pg.cloudNext;
                pg.cloudNext = pg.cloudBack;
                pg.cloudBack = old;
                pg.cloudTime = pg.nextTime;
                pg.nextTime = pg.cloudBuildTime;
                pg.backValid = false;
                events |= 256;
            }
        }
    }
    pg.cloudSeen = simTime;
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    (void)full;
}

bool PlanetRenderer::wantsBody(const Body& b, double px) {
    PlanetGpu& pg = get(b);
    pg.lastFrame = frame_;
    pg.priority = (float)px;
    pg.body = b;
    if (!isRocky(b.type)) return false;
    return pg.uploaded && px > 1.0;
}

double PlanetRenderer::surfaceHeight(const Body& b, const dvec3& dir) {
    auto it = planets_.find(b.id);
    if (it == planets_.end() || !it->second->macro) return 0.0;
    double water;
    double h = it->second->macro->height(dir, &water);
    return std::max(h, water);
}

// Angular radius of the dominant star seen from a body.
static double sunAngularRadius(const StarSystem& sys, const Body& b) {
    double best = 0, ang = 0;
    for (int k : sys.stars()) {
        const Body& s = sys.bodies[k];
        double d2 = glm::length2(s.pos - b.pos), e = s.luminosity / std::max(d2, 1.0);
        if (e > best) {
            best = e;
            ang = s.radius / std::sqrt(std::max(d2, 1.0));
        }
    }
    return ang;
}

void PlanetRenderer::updateShadows(Renderer& r, const FrameView& v, PlanetGpu& pg, const Body& b, const dvec3& camBody,
                                   const dvec3& fwdB, const dvec3& sunB) {
    const double R = b.radius, D = glm::length(camBody);
    if (shadowBody_ != b.id) {
        shadowBody_ = b.id;
        for (auto& c : cascades_) c.valid = false;
    }
    cascadeCount_ = 0;
    if (D > R * 6.0 || !terrainShadows) return;
    dvec3 n = camBody / D;
    double ground = surfaceHeight(b, n);
    double alt = std::max(D - R - ground, 0.0);
    dvec3 ahead = fwdB - n * glm::dot(fwdB, n);
    double al = glm::length(ahead);
    ahead = al > 1e-3 ? ahead / al : dvec3(0.0);

    // Shadow axes for the sun as it stands now.
    dvec3 right = glm::normalize(glm::cross(std::abs(sunB.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), sunB));
    dvec3 up = glm::cross(sunB, right);
    double pxAngle = 2.0 * std::tan(v.fovY * 0.5) / v.height;
    const double whole = R * 1.03 + std::max((double)pg.macro->maxH, 0.0);
    double radius = std::clamp(alt * 0.8, 300.0, whole);
    struct Inst {
        vec4 refRel, dir0, info;
    };
    bool stateSet = false;
    for (int c = 0; c < CASCADES; c++) {
        Cascade& cs = cascades_[c];
        cascadeCount_ = c + 1;
        bool all = radius > R * 0.5;
        if (all) radius = whole;
        // Quantised, so that changing altitude does not resize it all the time.
        double rad = all ? whole : std::pow(2.0, std::ceil(std::log2(radius) * 2.0) / 2.0);
        dvec3 center = all ? dvec3(0.0) : n * (R + ground) + ahead * (rad * 0.5 * std::clamp(al, 0.0, 1.0));
        bool redraw = !cs.valid || cs.radius != rad || glm::length(center - cs.center) > rad * 0.15 ||
                      glm::length(cs.sun - sunB) > (c == 0 ? 1.5e-4 : 2.5e-4) || frame_ - cs.frame > 240u ||
                      ((chunksGenerated > 0 || lastGenerated > 0) && frame_ - cs.frame > (1u << c));
        if (redraw) {
            bool keep = cs.valid && cs.radius == rad;
            cs.valid = true;
            cs.frame = frame_;
            events |= 1u << c;
            cs.radius = rad;
            cs.depth = all ? whole * 1.05 : rad * 1.6 + 40000.0;
            cs.right = right;
            cs.up = up;
            cs.sun = sunB;
            // The grid hangs on a point of the ground, and moves on from it by whole texels:
            // edges neither crawl as the camera moves nor jump as the sun does. (Counted from
            // the planet's centre, the slightest turn of the sun shifts the grid by many texels.)
            if (keep) {
                double texel = 2.0 * rad / SHADOW_SIZE;
                dvec3 by = center - cs.center;
                if (glm::length(by) > rad * 0.15) cs.center += right * (std::round(glm::dot(by, right) / texel) * texel) + up * (std::round(glm::dot(by, up) / texel) * texel) + sunB * glm::dot(by, sunB);
            } else cs.center = center;

            // The same chunks as the view where it has them (any other mesh would
            // shade itself), coarser ones outside of it.
            std::vector<Inst> inst;
            dmat3 toCs = glm::transpose(dmat3(right, up, sunB));
            auto add = [&](TerrainNode* t, vec4 part) {
                double arc = t->angRadius * 2.0 * R;
                inst.push_back({vec4(vec3(toCs * (t->dir0 * R - cs.center)), (float)t->layer),
                                vec4(vec3(t->dir0), (float)std::clamp(arc / 64.0 * 1.5 + 2.0, 2.0, 1500.0)), part});
            };
            std::function<void(TerrainNode*)> collect = [&](TerrainNode* t) {
                dvec3 rc = t->dir0 * (R + t->hCenter) - cs.center;
                double tr = t->angRadius * (R + t->hCenter) + t->hRange;
                double z = glm::dot(rc, sunB);
                double lat = glm::length(rc - sunB * z);
                if (lat > rad * 1.4143 + tr || z < -(rad * 1.5 + tr)) return;
                t->lastUsed = t->lastVisited = frame_;
                double dist = std::max(glm::length(t->dir0 * (R + t->hCenter) - camBody) - t->angRadius * R, 1.0);
                double px = t->angRadius * 2.0 * R / dist / pxAngle;
                bool want = t->splitFrame == frame_ || (px > lodPixels * 2.0 && t->level < 22);
                if (want && t->child[0]) {
                    bool ready = true;
                    for (auto& ch : t->child) ready &= ch->layer >= 0;
                    if (!ready)
                        for (auto& ch : t->child)
                            if (ch->layer < 0 && budget_ > 0 && free_.size() > 64) {
                                generate(r, pg, b, ch.get());
                                budget_--;
                            }
                    // Only the quarters that are missing (out of view, usually) come from this
                    // coarser chunk: all of it would shade the finer ground in view with a
                    // rough copy of itself, in patches with straight edges.
                    bool any = false;
                    for (auto& ch : t->child) any |= ch->layer >= 0;
                    if (any) {
                        for (int k = 0; k < 4; k++) {
                            float x = (float)((k & 1) * 32), y = (float)((k >> 1) * 32);
                            if (t->child[k]->layer >= 0) collect(t->child[k].get());
                            else if (t->layer >= 0) add(t, vec4(x, y, x + 32.0f, y + 32.0f));
                        }
                        return;
                    }
                } else if (want && budget_ > 0) makeChildren(t, pg.macro.get(), R);
                if (t->layer < 0) return;
                add(t, vec4(0.0f, 0.0f, 64.0f, 64.0f));
            };
            for (auto& root : pg.roots) collect(root.get());

            if (!stateSet) {
                stateSet = true;
                glEnable(GL_DEPTH_TEST);
                glDepthMask(GL_TRUE);
                glDepthFunc(GL_LESS);
                glClearDepth(1.0);
                glEnable(GL_DEPTH_CLAMP);
                glDisable(GL_CULL_FACE);
                glDisable(GL_BLEND);
                glViewport(0, 0, SHADOW_SIZE, SHADOW_SIZE);
                depth_.use();
                depth_.set("uPoolP", 0);
            }
            // (Generating chunks above changes the program.)
            depth_.use();
            poolP_.bind(0);
            shadowFbo_[c].bind();
            glClear(GL_DEPTH_BUFFER_BIT);
            if (!inst.empty()) {
                glBindBuffer(GL_SHADER_STORAGE_BUFFER, shadowInst_);
                glBufferData(GL_SHADER_STORAGE_BUFFER, inst.size() * sizeof(Inst), inst.data(), GL_STREAM_DRAW);
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, shadowInst_);
                depth_.set("uRot", mat3(toCs));
                depth_.set("uScale", vec2((float)cs.radius, (float)cs.depth));
                glBindVertexArray(gridVao_);
                glDrawElementsInstanced(GL_TRIANGLES, gridIndexCount_, GL_UNSIGNED_SHORT, nullptr, (GLsizei)inst.size());
                glBindVertexArray(0);
            }
            if (getenv("SHADOW_DEBUG")) LOGI("shadow cascade %d: %zu chunks, half width %.0f m", c, inst.size(), rad);
        }
        if (all) break;
        radius *= 6.0;
    }
    if (stateSet) {
        glDisable(GL_DEPTH_CLAMP);
        glClearDepth(0.0);
        glDepthFunc(GL_GREATER);
    }
}

void PlanetRenderer::setShadowUniforms(Shader& s, uint64_t body, const dvec3& camBody, double sunAngR) {
    int n = body == shadowBody_ ? cascadeCount_ : 0;
    mat3 rot[CASCADES];
    vec3 off[CASCADES];
    vec2 scale[CASCADES];
    for (int c = 0; c < n; c++) {
        const Cascade& cs = cascades_[c];
        dmat3 m = glm::transpose(dmat3(cs.right, cs.up, cs.sun));
        rot[c] = mat3(m);
        off[c] = vec3(m * (camBody - cs.center));
        scale[c] = vec2((float)cs.radius, (float)cs.depth);
    }
    s.set("uShadowCount", n);
    if (n) {
        glUniformMatrix3fv(s.loc("uShadowRot"), n, GL_FALSE, &rot[0][0][0]);
        s.setArr("uShadowOff", off, n);
        glUniform2fv(s.loc("uShadowScale"), n, &scale[0].x);
    }
    // Sun within ~25 degrees of the horizon: shadows reach far enough to see in the air.
    double sunUp = n ? glm::dot(cascades_[0].sun, glm::normalize(camBody)) : 1.0;
    s.set("uAirShadow", sunUp < 0.42 ? 1 : 0);
    s.set("uSunAngR", (float)sunAngR);
    s.set("uShadowMap", 11);
    shadowTex_.bind(11);
}

void PlanetRenderer::updateCloudShadow(PlanetGpu& pg, const Body& b, const dvec3& camBody, const dvec3& sunB, double simTime) {
    double D = glm::length(camBody);
    bool on = b.atm.clouds && !b.atm.opaqueDeck && pg.cloudsReady && pg.elevCube.id && D - b.radius < 150000.0 && cloudShadows && !getenv("NO_CLOUDS");
    if (csBody_ != b.id || !on) {
        csBody_ = on ? b.id : 0;
        csMap_[0].valid = csMap_[1].valid = false;
    }
    if (!on) return;
    dvec3 n = camBody / D;
    // Clouds drift slowly: redraw a map after a few frames, or when the camera or
    // the clouds have moved a couple of its texels.
    bool redraw[2];
    for (int k = 0; k < 2; k++) {
        const CloudShadowMap& m = csMap_[k];
        double moved = glm::length(m.n - n) * b.radius + std::abs(simTime - m.time) * 15.0;
        redraw[k] = !m.valid || frame_ - m.frame > (k == 0 ? 4u : 30u) || moved > (k == 0 ? 120.0 : 1500.0);
    }
    if (redraw[0] && redraw[1] && csMap_[0].valid && csMap_[1].valid) redraw[frame_ & 1] = false; // one a frame
    if (!redraw[0] && !redraw[1]) return;
    ensureCloudNoise();
    cloudShadow_.use();
    setAtmoUniforms(cloudShadow_, b);
    setWeatherUniforms(cloudShadow_, pg, 6, 3, simTime);
    setStormUniforms(cloudShadow_, b.id, 2);
    cloudShadow_.set("uHigh", 13);
    pg.highTex().bind(13);
    setNextMap(cloudShadow_, "uHighNext", pg, true, 5, simTime);
    cloudShadow_.set("uCloudNoise", 4);
    cloudNoise_.bind(4);
    cloudShadow_.set("uElevCube", 10);
    pg.elevCube.bind(10);
    cloudShadow_.set("uCloudR", (float)(b.radius + b.atm.cloudHeight));
    cloudShadow_.set("uCloudThick", b.atm.cloudThickness);
    cloudShadow_.set("uWeatherTexelM", (float)(b.radius * PI * 0.5 / 1024.0));
    cloudShadow_.set("uCloudOffset", vec3(pg.cloudOffset));
    cloudShadow_.set("uDensity", CLOUD_DENSITY);
    setOroUniforms(cloudShadow_, b.id, 1);
    {
        vec3 evo[4];
        for (int k = 0; k < 4; k++) evo[k] = vec3(pg.evo[k]);
        cloudShadow_.setArr("uEvo", evo, 4);
    }
    cloudShadow_.set("uSunB", vec3(sunB));
    cloudShadow_.set("uSize", CLOUD_SHADOW_SIZE);
    glBindImageTexture(0, cloudShadowTex_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RG16F);
    for (int k = 0; k < 2; k++) {
        CloudShadowMap& m = csMap_[k];
        if (!redraw[k]) continue;
        m.valid = true;
        events |= 16u << k;
        m.frame = frame_;
        m.time = simTime;
        m.n = n;
        m.e1 = glm::normalize(glm::cross(std::abs(n.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), n));
        m.e2 = glm::cross(n, m.e1);
        cloudShadow_.set("uLayer", k);
        cloudShadow_.set("uExtent", k == 0 ? 14000.0f : 100000.0f);
        cloudShadow_.set("uN", vec3(m.n));
        cloudShadow_.set("uE1", vec3(m.e1));
        cloudShadow_.set("uE2", vec3(m.e2));
        glDispatchCompute(CLOUD_SHADOW_SIZE / 8, CLOUD_SHADOW_SIZE / 8, 1);
    }
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void PlanetRenderer::setCloudShadowUniforms(Shader& s, uint64_t body) {
    bool on = csBody_ != 0 && csBody_ == body;
    s.set("uCloudShadowOn", on ? 1 : 0);
    s.set("uCloudShadow", 12);
    cloudShadowTex_.bind(12);
    if (!on) return;
    vec3 n[2] = {vec3(csMap_[0].n), vec3(csMap_[1].n)}, e1[2] = {vec3(csMap_[0].e1), vec3(csMap_[1].e1)},
         e2[2] = {vec3(csMap_[0].e2), vec3(csMap_[1].e2)};
    s.setArr("uCsN", n, 2);
    s.setArr("uCsE1", e1, 2);
    s.setArr("uCsE2", e2, 2);
    s.set("uCsExtent", vec2(14000.0f, 100000.0f));
}

void PlanetRenderer::setEclipses(Shader& s, const StarSystem& sys, int index, double simTime) {
    const Body& b = sys.bodies[index];
    dvec3 sun;
    sys.irradiance(b.pos, &sun);
    dmat3 toBody = glm::transpose(glm::mat3_cast(b.orientation(simTime)));
    double sa = sunAngularRadius(sys, b);
    vec4 occ[4];
    vec3 glow[4];
    int n = 0;
    for (size_t i = 0; i < sys.bodies.size() && n < 4; i++) {
        const Body& o = sys.bodies[i];
        if ((int)i == index || !o.alive || o.type == BodyType::Star) continue;
        dvec3 d = o.pos - b.pos;
        double along = glm::dot(d, sun);
        if (along <= 0.0) continue;
        double dist = glm::length(d);
        if (o.radius / dist < sa * 0.05) continue; // a transit, too small to notice
        double off = glm::length(d - sun * along);
        if (off > b.radius + o.radius + along * sa * 1.1) continue;
        occ[n] = vec4(vec3(toBody * d), (float)o.radius);
        // Air around the body in front bends sunset light into its shadow.
        glow[n++] = o.atm.present ? vec3(0.012f, 0.0028f, 0.0008f) : vec3(0.0f);
    }
    s.set("uOccCount", n);
    if (n) {
        s.setArr("uOcc", occ, n);
        s.setArr("uOccGlow", glow, n);
    }
    s.set("uSunAngR", (float)sa);
}

void PlanetRenderer::ensureCloudNoise() {
    if (cloudNoiseReady_) return;
    cloudNoise_.create3D(128, 128, 128, GL_RGBA8, 8);
    cloudNoiseGen_.use();
    glBindImageTexture(0, cloudNoise_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA8);
    glDispatchCompute(16, 16, 16);
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);
    cloudNoise_.bind(4);
    glGenerateMipmap(GL_TEXTURE_3D); // far clouds filter instead of aliasing
    cloudNoiseReady_ = true;
    if (const char* path = getenv("CLOUDNOISE_DUMP")) { // raw 128^3 RGBA8, for analysis
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        std::vector<uint8_t> px((size_t)128 * 128 * 128 * 4);
        cloudNoise_.bind(4);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glGetTexImage(GL_TEXTURE_3D, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        if (FILE* f = fopen(path, "wb")) {
            fwrite(px.data(), 1, px.size(), f);
            fclose(f);
        }
    }
}

void PlanetRenderer::keepLive(Renderer& r, const StarSystem& sys, int index, double simTime) {
    const Body& b = sys.bodies[index];
    PlanetGpu& pg = get(b);
    if (!pg.uploaded || pg.liveFrame == frame_) return;
    pg.liveFrame = frame_;
    dvec3 light(1, 0, 0);
    sys.irradiance(b.pos, &light);
    pg.sunB = glm::normalize(glm::inverse(b.orientation(simTime)) * light);
    updateSeason(pg, sys, index, simTime);
    updateClouds(r, pg, b, simTime, false);
}

bool PlanetRenderer::renderBody(Renderer& r, const FrameView& v, const StarSystem& sys, int index, double simTime,
                                const vec3& lightDir, float irradiance, const vec3& lightColor) {
    const Body& b = sys.bodies[index];
    PlanetGpu& pg = get(b);
    if (!pg.uploaded) return false;
    ensureLut(pg, b);
    pg.sunB = glm::normalize(glm::inverse(b.orientation(simTime)) * dvec3(lightDir));
    updateSeason(pg, sys, index, simTime);
    updateClouds(r, pg, b, simTime, false);
    pg.liveFrame = frame_;
    if (!pg.shown) {
        // The first time all it takes is made bit by bit, while the planet shows as it did.
        if (b.atm.clouds && !pg.cloudsReady) return false;
        int todo = 0;
        for (auto& root : pg.roots)
            if (root->layer < 0 && ++todo <= 2) generate(r, pg, b, root.get());
        if (todo > 2) return false;
        pg.shown = true;
    }
    const PlanetMacro& m = *pg.macro;

    dquat q = b.orientation(simTime);
    dmat3 Rm = glm::mat3_cast(q);
    dmat3 Ri = glm::transpose(Rm);
    dvec3 bodyRel = sys.bodyPos(index) - v.camPos;
    dvec3 camBody = Ri * (-bodyRel);
    double D = glm::length(camBody);
    double R = b.radius;
    // Horizon occluder: a sphere certainly inside the rendered surface (water
    // counts as surface), with an allowance for detail noise below the macro map.
    const double Rocc = R + std::min((double)m.minSurf, (double)m.maxH) - std::min(1500.0, 0.05 * R);
    double pxAngle = 2.0 * std::tan(v.fovY * 0.5) / v.height;
    int maxLevel = (int)std::ceil(std::log2(PI * R / (2.0 * 64.0 * 0.6)));
    maxLevel = std::clamp(maxLevel, 4, 22);

    // Camera frustum in the body frame.
    dmat3 camB = Ri * v.camRot;
    dvec3 cr = camB[0], cu = camB[1], cf = -camB[2];
    double th = std::tan(v.fovY * 0.5), tw = th * v.width / v.height;
    dvec3 planes[4] = {glm::normalize(glm::cross(cu, cf + cr * tw)), glm::normalize(glm::cross(cf - cr * tw, cu)),
                       glm::normalize(glm::cross(cf + cu * th, cr)), glm::normalize(glm::cross(cr, cf - cu * th))};
    // Make sure normals point inwards.
    for (auto& p : planes)
        if (glm::dot(p, cf) < 0) p = -p;

    std::vector<TerrainNode*> draw;
    std::vector<std::pair<double, TerrainNode*>> requests;
    const double horCam = D > Rocc ? std::acos(std::min(Rocc / D, 1.0)) : 0.0;
    // Hidden behind the horizon or outside the view frustum: such a node needs
    // no data at all, so its parent does not wait for it.
    auto culled = [&](const TerrainNode* n) {
        if (D > Rocc) {
            double camAng = std::acos(std::clamp(glm::dot(camBody / D, n->dir0), -1.0, 1.0));
            double top = R + n->hCenter + n->hRange;
            double hor = horCam + (top > Rocc ? std::acos(Rocc / top) : 0.0);
            if (camAng - n->angRadius > hor) return true;
        }
        dvec3 rc = n->dir0 * (R + n->hCenter) - camBody;
        double rad = n->angRadius * (R + n->hCenter) + n->hRange;
        for (auto& p : planes)
            if (glm::dot(rc, p) < -rad) return true;
        return false;
    };
    // Every visible node on the way to a drawn one is marked as used, so the
    // pool never evicts the fallback a parent needs; evicting one used to make
    // its parent drop all of its finer descendants, which were then evicted in
    // turn and rebuilt, over and over (flickering terrain at low altitude).
    // From orbit few chunks are in view: draw them twice as fine.
    const double splitPx = lodPixels * (1.0 - 0.5 * std::clamp((D - R) / (0.12 * R), 0.0, 1.0));
    std::function<void(TerrainNode*)> visit = [&](TerrainNode* n) {
        n->lastVisited = frame_;
        n->lastUsed = frame_;
        // LOD distance: from the chunk's horizontal extent at its centre height. The
        // vertical allowance in hRange is meant for culling; counting it here made
        // every small chunk within ~200 m split to the finest level.
        dvec3 rc = n->dir0 * (R + n->hCenter) - camBody;
        double dist = std::max(glm::length(rc) - n->angRadius * (R + n->hCenter), 1.0);
        double arc = n->angRadius * 2.0 * R;
        double px = arc / dist / pxAngle;
        bool wantSplit = px > splitPx && n->level < maxLevel;
        bool vis[4] = {false, false, false, false};
        auto childrenReady = [&]() {
            if (!n->child[0]) return false;
            for (int i = 0; i < 4; i++) {
                vis[i] = !culled(n->child[i].get());
                if (vis[i] && n->child[i]->layer < 0) return false;
            }
            return true;
        };
        if (wantSplit) {
            if (!n->child[0]) makeChildren(n, pg.macro.get(), R);
            if (childrenReady()) {
                n->splitFrame = frame_;
                for (int i = 0; i < 4; i++)
                    if (vis[i]) visit(n->child[i].get());
                return;
            }
            for (auto& ch : n->child) {
                if (culled(ch.get())) continue;
                if (ch->layer < 0) requests.push_back({ch->level * 1e9 + dist, ch.get()});
                else ch->lastUsed = frame_; // siblings waiting for the rest
            }
        }
        if (n->layer >= 0) {
            draw.push_back(n);
        } else {
            requests.push_back({n->level * 1e9 + dist - 1e8, n});
            if (childrenReady())
                for (int i = 0; i < 4; i++)
                    if (vis[i]) visit(n->child[i].get());
        }
    };
    // Roots must always exist.
    for (auto& root : pg.roots)
        if (root->layer < 0) generate(r, pg, b, root.get());
    for (auto& root : pg.roots)
        if (!culled(root.get())) visit(root.get());

    std::sort(requests.begin(), requests.end(), [](auto& a, auto& b) { return a.first < b.first; });
    if (getenv("LOD_DEBUG") && frame_ % 30 == 0) {
        int hist[24] = {0};
        for (auto* n : draw) hist[std::min(n->level, 23)]++;
        std::string hs;
        for (int i = 0; i < 24; i++)
            if (hist[i]) hs += std::to_string(i) + ":" + std::to_string(hist[i]) + " ";
        int reqLevelMin = requests.empty() ? -1 : requests.front().second->level;
        LOGI("lod %s: D-R=%.0f drawn [%s] requests %zu (min level %d) budget %d free %zu", b.name.c_str(), D - R, hs.c_str(),
             requests.size(), reqLevelMin, budget_, free_.size());
    }
    for (auto& [p, n] : requests) {
        if (budget_ <= 0) break;
        if (n->layer >= 0) continue;
        generate(r, pg, b, n);
        budget_--;
    }

    // Prune subtrees that have not been visited for a while.
    std::function<void(TerrainNode*)> prune = [&](TerrainNode* n) {
        if (!n->child[0]) return;
        bool stale = true;
        for (auto& ch : n->child)
            if (frame_ - ch->lastVisited < 600) stale = false;
        if (stale) {
            for (auto& ch : n->child) {
                freeNode(ch.get());
                ch.reset();
            }
            return;
        }
        for (auto& ch : n->child) prune(ch.get());
    };
    if (frame_ % 60 == 0)
        for (auto& root : pg.roots) prune(root.get());

    lastDraw_ = draw;
    if (draw.empty()) return true;

    // Shadows belong to the body the camera is at.
    dvec3 sunB = glm::normalize(Ri * dvec3(lightDir));
    {
        uint64_t nearest = 0;
        double best = 1e300;
        for (size_t i = 0; i < sys.bodies.size(); i++) {
            const Body& o = sys.bodies[i];
            if (!o.alive || !isRocky(o.type)) continue;
            double a = (glm::length(sys.bodyPos((int)i) - v.camPos) - o.radius) / o.radius;
            if (a < best) { best = a; nearest = o.id; }
        }
        if (nearest == b.id) {
            gpuProfile("terrain gen");
            updateShadows(r, v, pg, b, camBody, cf, sunB);
            gpuProfile("shadow maps");
            updateCloudShadow(pg, b, camBody, sunB, simTime);
            gpuProfile("cloud shadow");
            r.bindSceneFbo();
        }
    }
    struct Inst {
        vec4 refRel, dir0, info;
    };
    std::vector<Inst> inst;
    inst.reserve(draw.size());
    for (TerrainNode* n : draw) {
        dvec3 ref = bodyRel + Rm * (n->dir0 * R);
        double arc = n->angRadius * 2.0 * R;
        inst.push_back({vec4(vec3(ref), (float)n->layer), vec4(vec3(n->dir0), getenv("NO_SKIRT") ? 0.0f : (float)std::clamp(arc / 64.0 * 1.5 + 2.0, 2.0, 1500.0)),
                        vec4((float)n->level, 0, 0, 0)});
    }
    chunksDrawn += (int)draw.size();
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, instSsbo_);
    glBufferData(GL_SHADER_STORAGE_BUFFER, inst.size() * sizeof(Inst), inst.data(), GL_STREAM_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, instSsbo_);

    terrain_.use();
    terrain_.set("uBodyRot", mat3(Rm));
    terrain_.set("uPoolP", 0);
    terrain_.set("uPoolW", 1);
    terrain_.set("uPoolN", 2);
    terrain_.set("uPoolM", 3);
    terrain_.set("uPoolM2", 4);
    terrain_.set("uNoise3D", 5);
    terrain_.set("uClouds", 6);
    terrain_.set("uTransLUT", 7);
    poolP_.bind(0);
    poolW_.bind(1);
    poolN_.bind(2);
    poolM_.bind(3);
    poolM2_.bind(4);
    r.noise3DMip().bind(5);
    if (pg.cloudsReady) {
        pg.cloudTex().bind(6);
        setNextMap(terrain_, "uCloudsNext", pg, false, 8, simTime);
    } else terrain_.set("uCloudsNext", 8), terrain_.set("uWeatherMix", 0.0f);
    if (pg.lutReady) pg.lut.bind(7);
    setAtmoUniforms(terrain_, b);
    terrain_.set("uSunDirBody", vec3(Ri * dvec3(lightDir)));
    terrain_.set("uSunIrr", irradiance);
    terrain_.set("uSunColor", lightColor);
    terrain_.set("uCamBody", vec3(camBody));
    dvec3 cm = glm::mod(camBody, dvec3(1024.0));
    terrain_.set("uCamMod", vec3(cm));
    terrain_.set("uType", surfaceType(b.type));
    terrain_.set("uLump", b.small ? 1 : 0);
    terrain_.set("uLiquid", b.surf.liquid != 0 && b.surf.waterFraction > 0 ? b.surf.liquid : 0);
    terrain_.set("uLife", b.surf.life ? 1 : 0);
    terrain_.set("uIceCap", b.surf.iceCap);
    terrain_.set("uVolcanism", std::max(b.surf.volcanism, 0.0f));
    terrain_.set("uTime", (float)std::fmod(simTime, 10000.0));
    terrain_.set("uRock", b.surf.rockColor);
    terrain_.set("uRock2", b.surf.rockColor2);
    terrain_.set("uSand", b.surf.sandColor);
    terrain_.set("uLiquidColor", b.surf.liquidColor);
    terrain_.set("uVeg", b.surf.vegColor);
    terrain_.set("uIce", b.surf.iceColor);
    terrain_.set("uHasClouds", (b.atm.clouds && pg.cloudsReady) ? 1 : 0);
    terrain_.set("uCloudR", (float)(R + b.atm.cloudHeight));
    terrain_.set("uElevCube", 10);
    pg.elevCube.bind(10);
    setSeasonUniforms(terrain_, pg);
    // Glowing lava: visible-band radiance of rock near 1300 K, comparable to
    // sunlit ground even close to the star.
    terrain_.set("uLavaRadiance", (float)((b.type == BodyType::Lava ? 1.0e5 : 3.0e4) * W_TO_SCENE));
    terrain_.set("uDebug", debugMode);
    {
        bool before = cloudPrev_.body == b.id && cloudPrev_.frame + 1 == frame_ && cloudCol_[cloudCur_].id && !getenv("NO_CLOUDS") && !getenv("NO_HIDING");
        terrain_.set("uHidden", before ? 1 : 0);
        terrain_.set("uCloudBefore", 13);
        terrain_.set("uCloudBeforeInfo", 14);
        if (before) {
            cloudCol_[cloudCur_].bind(13);
            cloudDist_[cloudCur_].bind(14);
            terrain_.set("uBeforeProj", cloudPrev_.viewProj);
        }
    }
    terrain_.set("uCloudThick", b.atm.cloudThickness);
    terrain_.set("uFarShadows", cloudsAreVolumes(pg, b, glm::length(camBody), pxAngle) ? 1 : 0);
    {
        bool here = localWx_.body == b.id && localWx_.belowBase && b.type != BodyType::Desert;
        float rain = here && !localWx_.snow ? std::max(localWx_.w.z, localWx_.hail) : 0.0f;
        if (getenv("FORCE_PRECIP") && here && !localWx_.snow) rain = 0.8f;
        if (rain < 0.04f) rain = 0.0f;
        dvec3 up = glm::normalize(camBody), e1 = glm::normalize(glm::cross(up, dvec3(0.37, 0.61, 0.7)));
        terrain_.set("uRain", rain);
        terrain_.set("uRipE1", vec3(e1));
        terrain_.set("uRipE2", vec3(glm::cross(up, e1)));
        terrain_.set("uDropScale", b.type == BodyType::Titan ? 2.0f : localWx_.hail > 0.1f ? 1.6f : 1.0f);
        // Hailstones pile up while it hails and melt within a quarter of an hour.
        double dt = lastHail_ < 0 ? 0.0 : std::clamp(simTime - lastHail_, 0.0, 600.0);
        lastHail_ = simTime;
        hailCover_ = here ? (float)std::clamp(hailCover_ + (localWx_.hail > 0.05f ? localWx_.hail * dt / 60.0 : -dt / 900.0), 0.0, 1.0) : 0.0f;
        if (getenv("FORCE_HAIL") && here) hailCover_ = std::max(hailCover_, 0.6f);
        terrain_.set("uHailCover", hailCover_);
    }
    setShadowUniforms(terrain_, b.id, camBody, sunAngularRadius(sys, b));
    setCloudShadowUniforms(terrain_, b.id);
    setEclipses(terrain_, sys, index, simTime);
    setLightning(terrain_, b.id, v.time, camBody, W_TO_SCENE, W_TO_SCENE / PI * r.exposure(), false, vec3(1.0f)); // the land around it lights up for an instant
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glBindVertexArray(gridVao_);
    glDrawElementsInstanced(GL_TRIANGLES, gridIndexCount_, GL_UNSIGNED_SHORT, nullptr, (GLsizei)inst.size());
    glBindVertexArray(0);
    gpuProfile("terrain");
    return true;
}

bool PlanetRenderer::probeWeather(const Body& b, const std::vector<vec3>& dirs, std::vector<vec4>& out, std::vector<vec4>* high,
                                  std::vector<AirProbe>* air, bool raw) {
    out.clear();
    auto it = planets_.find(b.id);
    if (it == planets_.end() || !it->second->cloudsReady || dirs.empty()) return false;
    if (!probeIn_) {
        glGenBuffers(1, &probeIn_);
        glGenBuffers(1, &probeOut_);
    }
    std::vector<vec4> in(dirs.size());
    for (size_t i = 0; i < dirs.size(); i++) in[i] = vec4(dirs[i], 0.0f);
    if (dirs.size() > probeCap_) {
        probeCap_ = dirs.size();
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, probeIn_);
        glBufferData(GL_SHADER_STORAGE_BUFFER, probeCap_ * sizeof(vec4), nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, probeOut_);
        glBufferData(GL_SHADER_STORAGE_BUFFER, probeCap_ * 5 * sizeof(vec4), nullptr, GL_DYNAMIC_READ);
    }
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, probeIn_);
    glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, in.size() * sizeof(vec4), in.data());
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, probeIn_);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, probeOut_);
    probe_.use();
    probe_.set("uCount", (int)dirs.size());
    setWeatherUniforms(probe_, *it->second, 6, 4, it->second->cloudSeen);
    setStormUniforms(probe_, raw ? 0 : b.id, 5);
    probe_.set("uHigh", 13);
    it->second->highTex().bind(13);
    setNextMap(probe_, "uHighNext", *it->second, true, 8, it->second->cloudSeen);
    setAirUniforms(probe_, *it->second, b, it->second->cloudSeen);
    setOroUniforms(probe_, b.id, 3);
    glDispatchCompute((GLuint)((dirs.size() + 63) / 64), 1, 1);
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    std::vector<vec4> both(dirs.size() * 5);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, probeOut_);
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, both.size() * sizeof(vec4), both.data());
    out.resize(dirs.size());
    if (high) high->resize(dirs.size());
    if (air) air->resize(dirs.size());
    for (size_t i = 0; i < dirs.size(); i++) {
        out[i] = both[i * 5];
        if (high) (*high)[i] = both[i * 5 + 1];
        if (air) (*air)[i] = {both[i * 5 + 2], both[i * 5 + 3], both[i * 5 + 4]};
    }
    return true;
}

void PlanetRenderer::updateLocalWeather(const FrameView& v, const StarSystem& sys, double simTime) {
    // The body whose cloud layer the camera is under or in.
    int bi = -1;
    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (!b.alive || !b.atm.clouds || !isRocky(b.type) || b.atm.opaqueDeck) continue;
        double alt = glm::length(v.camPos - sys.bodyPos((int)i)) - b.radius;
        if (alt < b.atm.cloudHeight + b.atm.cloudThickness + 10000.0) bi = (int)i; // (bases rise over highlands)
    }
    if (bi < 0) {
        localWx_ = LocalWeather();
        return;
    }
    const Body& b = sys.bodies[bi];
    auto it = planets_.find(b.id);
    if (it == planets_.end() || !it->second->cloudsReady || !it->second->macro) return;
    PlanetGpu& pg = *it->second;
    dquat q = b.orientation(simTime);
    dvec3 camB = glm::inverse(q) * (v.camPos - sys.bodyPos(bi));
    double camR = glm::length(camB);
    dvec3 dirB = camB / camR;
    if (localWx_.body != b.id || frame_ % 8 == 0) {
        events |= 64;
        std::vector<vec4> w, hi;
        std::vector<AirProbe> air;
        if (probeWeather(b, {vec3(dirB)}, w, &hi, &air)) localWx_.w = w[0], localWx_.high = hi[0], localWx_.oro = air[0].oro;
        localWx_.body = b.id;
        vec4 m0, m1;
        pg.macro->sample(dirB, m0, m1);
        double water, ground = pg.macro->height(dirB, &water);
        localWx_.ground = (float)ground;
        localWx_.water = water > ground ? water : -1e9;
        localWx_.fall = weather::fallScale(b);
        double surface = std::max(ground, water);
        localWx_.groundTempC = (float)(m1.x - 6.5e-3 * (std::max(ground, 0.0) - std::max((double)m0.x, 0.0)));
        if (!air.empty() && air[0].air.x > -1e8f) {
            const AirProbe& a = air[0];
            localWx_.airC = a.air.x - 6.5e-3 * (std::max(surface, 0.0) - std::max((double)pg.macro->relief(dirB).x, 0.0));
            localWx_.groundTempC = (float)localWx_.airC;
            // (Colder up here than in the mean: closer to saturation.)
            localWx_.humidity = std::clamp((double)a.air.y * std::exp(0.0645 * (a.air.x - localWx_.airC) * 0.5), 0.02, 1.0);
            localWx_.waterHere = localWx_.water > -1e8 ? 1.0 : 0.0;
            bool lake = water > 1.0;
            vec4 season = pg.season.at(std::asin(std::clamp(dirB.z, -1.0, 1.0)));
            localWx_.waterC = std::max((double)m1.x + (lake ? season.z + 1.0f : season.y), b.surf.liquid == 1 ? (lake ? 0.0 : -1.8) : -1e9);
            localWx_.lift = a.past.x;
            localWx_.sink = a.past.y;
            localWx_.heat = a.past.z;
            localWx_.chill = a.past.w;
            // In the fog, or above it?
            localWx_.fog = a.oro.w * (1.0 - smoothstepd(-30.0, 30.0, camR - b.radius - a.oro.z));
        }
        // (On a mountain that stands up into the cloud it rains and snows as well.)
        localWx_.belowBase = camR < pg.macro->cloudBaseR(dirB, b.radius, b.atm.cloudHeight) + 0.08 * b.atm.cloudThickness * (1.0 + 2.0 * localWx_.w.y);
        localWx_.snow = localWx_.groundTempC < 0.5f && b.type != BodyType::Titan;
        {
            // Hail falls in streaks from the core of a storm, passing in minutes.
            dvec3 sun;
            sys.irradiance(b.pos, &sun);
            double odds = weather::hailOdds(b, siteAt(b, *pg.macro, dirB, localWx_.w, air.empty() ? AirProbe{vec4(0.0f), vec4(-1e9f), vec4(0.0f)} : air[0], glm::normalize(glm::inverse(q) * sun)));
            dvec3 m = dirB * b.radius;
            double a = std::sin(glm::dot(m, dvec3(0.61, 0.33, 0.72)) / 1900.0 + simTime / 260.0) * std::sin(glm::dot(m, dvec3(-0.42, 0.81, 0.4)) / 2700.0 - simTime / 330.0);
            localWx_.hail = (float)(odds * smoothstepd(0.1, 0.6, a));
            localWx_.hailMm = (float)(6.0 + 45.0 * odds * std::pow(weather::chance01(b.surf.seed, (int64_t)(m.x / 40000.0), (int64_t)(m.y / 40000.0), (int64_t)(simTime / 3600.0), 5), 2.0));
            if (const char* f = getenv("FORCE_HAIL")) { // testing: size in mm
                localWx_.hail = 0.8f;
                localWx_.hailMm = (float)atof(f);
            }
        }
        if (const char* f = getenv("FORCE_PRECIP")) localWx_.snow = std::string(f) == "snow"; // testing
    }
    // The shared wind model near the ground, stronger under storms. Gusts build
    // and veer over tens of seconds, more so in storms.
    dvec3 mean = localWind(b, dirB, simTime, camR - b.radius - std::max((double)localWx_.ground, localWx_.water)) * (1.0 + 0.8 * localWx_.w.w);
    if (b.type == BodyType::Desert) {
        // It takes a gale to raise a dust storm.
        double gale = 26.0 * smoothstepd(0.15, 0.9, localWx_.w.z), sp = glm::length(mean);
        dvec3 along = sp > 0.1 ? mean / sp : glm::normalize(glm::cross(dvec3(0, 0, 1), dirB) + dvec3(1e-9));
        mean = along * std::hypot(sp, gale);
    }
    double t = v.time, storm = localWx_.w.w;
    double g = 1.0 + (0.18 * std::sin(t * 0.21 + 1.3) + 0.12 * std::sin(t * 0.53 + 0.7)) * (1.0 + storm);
    double veer = (0.15 + 0.2 * storm) * std::sin(t * 0.13 + 2.0);
    dvec3 gusty = (mean * std::cos(veer) + glm::cross(dirB, mean) * std::sin(veer)) * g;
    localWx_.windMeanB = mean;
    localWx_.windB = gusty;
    dvec3 north = glm::normalize(dvec3(0, 0, 1) - dirB * dirB.z);
    dvec3 east = glm::cross(north, dirB);
    double we = glm::dot(localWx_.windB, east), wn = glm::dot(localWx_.windB, north);
    localWx_.windSpeed = std::sqrt(we * we + wn * wn);
    localWx_.windFromDeg = std::fmod(std::atan2(-we, -wn) * 180.0 / PI + 360.0, 360.0);
}

std::string PlanetRenderer::cloudNames(const Body& b) const {
    const LocalWeather& x = localWx_;
    std::vector<std::string> n;
    float cov = x.w.x, type = x.w.y;
    if (b.atm.opaqueDeck) return "Unbroken sulfuric acid deck";
    if (cov > 0.12f && b.type != BodyType::Desert) {
        const char* low = x.w.z > 0.25f && cov > 0.75f && type < 0.6f ? "nimbostratus"
                          : type < 0.1f  ? "stratus"
                          : type < 0.36f ? "stratocumulus"
                          : type < 0.62f ? "cumulus"
                          : type < 0.82f ? "towering cumulus"
                                         : "cumulonimbus";
        n.push_back(low);
    }
    if (x.ground > 900.0f && x.windSpeed > 6.0) n.push_back("lenticular clouds");
    if (x.high.z > (x.high.w < 0.45f ? 0.42f : 0.25f)) n.push_back(x.high.w < 0.45f ? "altostratus" : "altocumulus"); // (less of a sheet is only shreds)
    if (x.high.x > 0.22f) n.push_back(x.high.y < 0.4f ? "cirrus" : x.high.y < 0.72f ? "cirrostratus" : "cirrocumulus");
    if (n.empty()) return "";
    std::string s;
    for (size_t i = 0; i < n.size(); i++) s += (i ? ", " : "") + n[i];
    if (b.type == BodyType::Titan) s = "methane " + s;
    if (b.type == BodyType::Desert) s = "ice " + s;
    s[0] = (char)std::toupper(s[0]);
    return s;
}

weather::Site PlanetRenderer::siteAt(const Body& b, const PlanetMacro& m, const dvec3& dir, const vec4& w, const AirProbe& air, const dvec3& sunB) const {
    weather::Site s;
    vec4 m0, m1;
    m.sample(dir, m0, m1);
    s.cover = w.x;
    s.type = w.y;
    s.precip = w.z;
    s.storm = w.w;
    s.tempC = s.waterC = m1.x;
    if (air.air.x > -1e8f) {
        s.tempC = air.air.x;
        s.humidity = air.air.y;
        s.waterC = air.air.w;
    }
    s.rough = m1.z;
    s.latitude = std::asin(std::clamp(dir.z, -1.0, 1.0));
    s.sunUp = glm::dot(dir, sunB);
    s.water = m.hasSea && m0.x < 0.0f;
    return s;
}

// The vortex of one cell, if the dice fall that way. Everything about it follows
// from the seed, the place and the time.
bool PlanetRenderer::makeTwister(const Body& b, const PlanetMacro& m, const TwisterCell& c, double simTime, Twister& t) const {
    uint32_t sd = b.surf.seed;
    auto h = [&](int k) { return weather::chance01(sd, c.x, c.y, c.slot, k); };
    if (c.odds.kind == weather::Vortex::None || h(0) >= c.odds.chance) return false;
    double life = c.odds.kind == weather::Vortex::DustDevil ? 200.0 + 700.0 * h(1) : 500.0 + 900.0 * h(1);
    double start = c.slot * weather::TORNADO_SLOT + h(2) * std::max(weather::TORNADO_SLOT - life, 0.0);
    double age = simTime - start;
    if (age < 0.0 || age > life) return false;
    t.cell = c;
    t.kind = c.odds.kind;
    // Most are weak; only the best storms breed violent ones.
    double v = std::pow(h(3), 2.2);
    t.ef = c.odds.kind == weather::Vortex::DustDevil ? 0.0 : std::min(5.4 * v * c.odds.power + 0.4 * h(4), 5.4);
    t.wind = 32.0 + 13.0 * t.ef;
    if (t.kind == weather::Vortex::Tornado) t.r0 = 20.0 + 30.0 * h(5) + 62.0 * t.ef * (0.4 + h(5));
    else if (t.kind == weather::Vortex::Waterspout) t.r0 = 8.0 + 22.0 * h(5);
    else {
        // Thin air under weak gravity raises them kilometres high.
        double big = std::clamp(9.8 / (b.gm() / (b.radius * b.radius)), 0.5, 4.0) * (b.atm.pressure < 0.1 ? 2.5 : 1.0);
        t.r0 = (4.0 + 14.0 * h(5)) * big;
        t.height = (150.0 + 900.0 * h(6) * h(6)) * big;
        t.wind = 14.0 + 14.0 * h(3);
    }
    // Travels with its storm.
    dvec3 e1 = glm::normalize(glm::cross(std::abs(c.dir.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), c.dir)), e2 = glm::cross(c.dir, e1);
    dvec3 jitter = (e1 * (h(7) - 0.5) + e2 * (h(8) - 0.5)) * (weather::TORNADO_CELL * 0.7);
    double sp = glm::length(c.drift);
    dvec3 go = sp > 0.5 ? c.drift / sp : e1;
    double pace = t.kind == weather::Vortex::DustDevil ? 4.0 : 9.0 + 8.0 * h(9);
    dvec3 side = glm::cross(c.dir, go);
    t.dirB = glm::normalize(c.dir * b.radius + jitter + go * (pace * (age - life * 0.5)) + side * (std::sin(age / 90.0) * 120.0));
    double water;
    double ground = m.height(t.dirB, &water);
    t.foot = b.radius + std::max(ground, water);
    if (t.kind == weather::Vortex::Waterspout && water < ground) return false; // ran ashore
    if (t.kind != weather::Vortex::DustDevil) {
        t.height = std::max(m.cloudBaseR(t.dirB, b.radius, b.atm.cloudHeight) - t.foot + 80.0, 300.0);
        t.rTop = t.r0 * 2.0 + t.height * (t.kind == weather::Vortex::Waterspout ? 0.05 : 0.11 + 0.05 * t.ef);
        t.lean = (go * (0.10 + 0.25 * h(10)) + side * (0.2 * (h(11) - 0.5))) * t.height * -1.0;
    } else {
        t.rTop = t.r0 * 2.6;
        t.lean = go * (0.12 * t.height);
    }
    double fade = std::min(life * 0.2, 110.0);
    t.grow = std::min(smoothstepd(0.0, fade, age), smoothstepd(0.0, fade * 0.8, life - age));
    // The wind at the edge of the core sets how fast it seems to turn (cyclonic).
    t.turns = std::fmod(simTime * t.wind / std::max(t.r0 * 1.6, 20.0), 2.0 * PI * 1000.0) * (t.dirB.z >= 0 ? 1.0 : -1.0);
    return true;
}

void PlanetRenderer::updateTwisters(const FrameView& v, const StarSystem& sys, double simTime) {
    twisters_.clear();
    localWx_.tornadoPerHour = localWx_.spoutPerHour = 0;
    int bi = -1;
    for (size_t i = 0; i < sys.bodies.size(); i++)
        if (localWx_.body && sys.bodies[i].id == localWx_.body) bi = (int)i;
    if (bi < 0) { twisterCells_.clear(); return; }
    const Body& b = sys.bodies[bi];
    PlanetGpu& pg = get(b);
    if (!pg.macro || !pg.cloudsReady) return;
    dquat q = b.orientation(simTime);
    dvec3 camB = glm::inverse(q) * (v.camPos - sys.bodyPos(bi));
    dvec3 dirB = glm::normalize(camB), sun;
    sys.irradiance(b.pos, &sun);
    dvec3 sunB = glm::normalize(glm::inverse(q) * sun);
    const double R = b.radius, cellA = weather::TORNADO_CELL / R;
    int64_t slot = (int64_t)std::floor(simTime / weather::TORNADO_SLOT);
    // The weather of the cells around, every second or so (or when time leaps).
    bool leap = std::abs(simTime - twisterSim_) > 120.0;
    if (v.time - twisterScan_ > 1.0 || leap) {
        twisterScan_ = v.time;
        twisterSim_ = simTime;
        twisterCells_.clear();
        double lat = std::asin(std::clamp(dirB.z, -1.0, 1.0)), lon = std::atan2(dirB.y, dirB.x);
        int64_t row0 = (int64_t)std::floor(lat / cellA);
        std::vector<vec3> dirs;
        for (int64_t y = row0 - 3; y <= row0 + 3; y++) {
            double la = (y + 0.5) * cellA;
            if (std::abs(la) > 1.5) continue;
            double w = cellA / std::cos(la);
            int64_t col0 = (int64_t)std::floor(lon / w);
            for (int64_t x = col0 - 3; x <= col0 + 3; x++) {
                double lo = (x + 0.5) * w;
                TwisterCell c;
                c.x = x;
                c.y = y;
                c.slot = slot;
                c.dir = dvec3(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
                twisterCells_.push_back(c);
                dirs.push_back(vec3(c.dir));
            }
        }
        std::vector<vec4> w;
        std::vector<AirProbe> air;
        if (!probeWeather(b, dirs, w, nullptr, &air, true)) { twisterCells_.clear(); return; }
        for (size_t k = 0; k < twisterCells_.size(); k++) {
            TwisterCell& c = twisterCells_[k];
            c.odds = weather::vortexOdds(b, siteAt(b, *pg.macro, c.dir, w[k], air[k], sunB));
            c.drift = weather::wind(b, c.dir, simTime, 0.8);
        }
    }
    if (twisterBody_ != b.id) twisterStanding_.clear();
    twisterBody_ = b.id;
    std::erase_if(twisterStanding_, [&](const TwisterCell& c) { return c.slot != slot; });
    for (TwisterCell& c : twisterCells_) {
        c.slot = slot;
        // Chance within ~30 km in an hour, dust devils aside.
        if (c.odds.kind != weather::Vortex::DustDevil && glm::length(c.dir * R - dirB * R) < 45000.0) {
            double& p = c.odds.kind == weather::Vortex::Tornado ? localWx_.tornadoPerHour : localWx_.spoutPerHour;
            p = 1.0 - (1.0 - p) * std::pow(1.0 - c.odds.chance, 3600.0 / weather::TORNADO_SLOT);
        }
        TwisterCell* held = nullptr;
        for (TwisterCell& s : twisterStanding_)
            if (s.x == c.x && s.y == c.y) held = &s;
        Twister t;
        if (!makeTwister(b, *pg.macro, held ? *held : c, simTime, t)) continue;
        if (!held) {
            // (One already under way when first seen fades in, rather than popping up.)
            c.seen = leap ? -1e9 : v.time;
            twisterStanding_.push_back(c);
            held = &twisterStanding_.back();
        }
        t.grow *= smoothstepd(0.0, 12.0, v.time - held->seen);
        twisters_.push_back(t);
    }
    if (forced_.kind != weather::Vortex::None && forced_.ef >= 0) {
        if (forced_.fresh) {
            forced_.fresh = false;
            dvec3 f = glm::inverse(q) * (-v.camRot[2]);
            f = glm::normalize(f - dirB * glm::dot(f, dirB) + dvec3(1e-9));
            TwisterCell c{};
            c.dir = glm::normalize(dirB + f * (forced_.distance / R));
            c.odds = {forced_.kind, 2.0, 1.0};
            c.slot = slot;
            Twister t;
            for (int k = 0; k < 4000; k++) { // any dice that make one now
                c.x = k;
                if (makeTwister(b, *pg.macro, c, simTime, t) && t.grow > 0.95) break;
            }
            // ... then set down where asked.
            t.dirB = c.dir;
            double water, ground = pg.macro->height(t.dirB, &water);
            t.foot = R + std::max(ground, water);
            if (forced_.kind != weather::Vortex::DustDevil) {
                t.height = std::max(pg.macro->cloudBaseR(t.dirB, R, b.atm.cloudHeight) - t.foot + 80.0, 300.0);
                t.ef = forced_.ef;
                t.wind = 32.0 + 13.0 * t.ef;
                t.r0 = forced_.kind == weather::Vortex::Waterspout ? 16.0 : 35.0 + 62.0 * t.ef * 0.7;
                t.rTop = t.r0 * 2.0 + t.height * (forced_.kind == weather::Vortex::Waterspout ? 0.05 : 0.11 + 0.05 * t.ef);
            }
            t.grow = 1.0;
            forcedAt_ = t;
        }
        forcedAt_.turns = std::fmod(simTime * forcedAt_.wind / std::max(forcedAt_.r0 * 1.6, 20.0), 2.0 * PI * 1000.0) * (dirB.z >= 0 ? 1.0 : -1.0);
        twisters_.push_back(forcedAt_);
    }
    for (Twister& t : twisters_) t.distance = glm::length(t.dirB * t.foot - camB);
    std::sort(twisters_.begin(), twisters_.end(), [](const Twister& a, const Twister& c) { return a.distance < c.distance; });
    // The wind around the nearest: rising towards the core, falling off outside it.
    if (!twisters_.empty()) {
        const Twister& t = twisters_[0];
        dvec3 d = dirB - t.dirB * glm::dot(dirB, t.dirB);
        double rho = std::max(glm::length(d) * R, 1.0), rc = t.r0 * 1.4;
        double w = t.wind * (rho < rc ? rho / rc : rc / rho) * t.grow;
        if (w > 1.0) {
            dvec3 out = glm::normalize(d);
            dvec3 round = glm::cross(t.dirB, out) * (dirB.z >= 0 ? 1.0 : -1.0);
            localWx_.windB += round * w - out * (w * 0.35);
            localWx_.windSpeed = glm::length(localWx_.windB);
            dvec3 north = glm::normalize(dvec3(0, 0, 1) - dirB * dirB.z), east = glm::cross(north, dirB);
            localWx_.windFromDeg = std::fmod(std::atan2(-glm::dot(localWx_.windB, east), -glm::dot(localWx_.windB, north)) * 180.0 / PI + 360.0, 360.0);
        }
    }
}

void PlanetRenderer::holdTwister(const Body& b, const Twister& t) {
    if (twisterBody_ != b.id) twisterStanding_.clear();
    twisterBody_ = b.id;
    twisterStanding_.push_back(t.cell);
}

std::vector<PlanetRenderer::Twister> PlanetRenderer::findTwisters(const Body& b, const dvec3& sunB, double simTime, weather::Vortex kind, int* cells) {
    std::vector<Twister> out;
    if (cells) *cells = 0;
    PlanetGpu& pg = get(b);
    if (!pg.macro || !pg.cloudsReady) return out;
    const double cellA = weather::TORNADO_CELL / b.radius;
    int64_t slot = (int64_t)std::floor(simTime / weather::TORNADO_SLOT);
    std::vector<TwisterCell> cs;
    std::vector<vec3> dirs;
    int rows = (int)(1.3 / cellA);
    for (int64_t y = -rows; y <= rows; y++) {
        double la = (y + 0.5) * cellA, w = cellA / std::cos(la);
        for (int64_t x = (int64_t)(-PI / w); x <= (int64_t)(PI / w); x++) {
            double lo = (x + 0.5) * w;
            TwisterCell c;
            c.x = x;
            c.y = y;
            c.slot = slot;
            c.dir = dvec3(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
            if (glm::dot(c.dir, sunB) < 0.15) continue;
            cs.push_back(c);
            dirs.push_back(vec3(c.dir));
        }
    }
    std::vector<vec4> w;
    std::vector<AirProbe> air;
    if (!probeWeather(b, dirs, w, nullptr, &air, true)) return out;
    double expected = 0;
    for (size_t k = 0; k < cs.size(); k++) {
        TwisterCell& c = cs[k];
        c.odds = weather::vortexOdds(b, siteAt(b, *pg.macro, c.dir, w[k], air[k], sunB));
        if (c.odds.kind != kind || c.odds.chance < 1e-3) continue;
        if (cells) (*cells)++;
        expected += c.odds.chance;
        c.drift = weather::wind(b, c.dir, simTime, 0.8);
        Twister t;
        if (makeTwister(b, *pg.macro, c, simTime, t)) out.push_back(t);
    }
    LOGI("vortices of kind %d on %s: %zu cells looked at, %d with a chance, %.2f expected per %.0f min, %zu standing now", (int)kind, b.name.c_str(), cs.size(),
         cells ? *cells : -1, expected, weather::TORNADO_SLOT / 60.0, out.size());
    std::sort(out.begin(), out.end(), [](const Twister& a, const Twister& c) { return a.ef * 10 + a.grow > c.ef * 10 + c.grow; });
    return out;
}

double PlanetRenderer::rnd() {
    lightningRng_ = splitmix64(lightningRng_);
    return (double)(lightningRng_ >> 11) * (1.0 / 9007199254740992.0);
}

float PlanetRenderer::flashIntensity(const Flash& f, double now) const {
    double t = now - f.start;
    if (t < 0.0 || t > f.dur + 0.4) return 0.0f;
    if (getenv("HOLD_FLASH")) return f.strength; // testing
    // Return strokes: sharp pulses, with a dimmer continuing current between them.
    double I = t < f.dur ? 0.12 : 0.12 * std::exp(-(t - f.dur) / 0.08);
    for (int k = 0; k < f.nStrokes; k++)
        if (t >= f.strokes[k]) I += std::exp(-(t - f.strokes[k]) / 0.035);
    return (float)(I * f.strength);
}

bool PlanetRenderer::setLightning(Shader& s, uint64_t body, double now, const dvec3& camB, double unit, double shown, bool clouds, const vec3& color) {
    // At 1 km a bolt gives some 30 W/m2 for as long as a stroke is seen; one inside a cloud, which only
    // glows through it, less. By day that is a flicker; an eye used to the night would see
    // nothing but white, so there it is held to some times what white is just then.
    auto held = [&](double w, double most) { return w * most / (most + w * shown); };
    const float BOLT = (float)((clouds ? held(30.0, 11.0) : held(60.0, 60.0)) * unit), GLOW = (float)((clouds ? held(60.0, 7.0) / 6.0 : held(10.0, 5.0)) * unit);
    struct One { const Flash* f; float I, near; };
    std::vector<One> all;
    for (const Flash& f : flashes_) {
        float I = flashIntensity(f, now);
        if (f.body != body || I < 0.01f) continue;
        double d = glm::length(f.posB - camB) / 10000.0;
        all.push_back({&f, I, (float)(I / (1.0 + d * d))});
    }
    std::sort(all.begin(), all.end(), [](const One& a, const One& b) { return a.near > b.near; });
    vec4 in[8], along[16];
    int n = 0, m = 0;
    for (const One& o : all) {
        if (n < 8) in[n++] = vec4(vec3(o.f->posB), o.I * GLOW);
        if (m < 4 && !o.f->bolt.empty()) {
            for (int k = 0; k < 4; k++) along[m * 4 + k] = vec4(vec3(o.f->light[k]), o.I * BOLT * 0.25f);
            m++;
        }
    }
    s.set("uFlashCount", n);
    s.set("uBoltCount", m);
    s.set("uFlashAir", (float)(held(40.0, 200.0) / held(30.0, 11.0)));
    s.set("uFlashCol", vec3(0.72f, 0.8f, 1.0f) / glm::max(color, vec3(0.05f)));
    if (n) glUniform4fv(s.loc("uFlashes"), n, &in[0].x);
    if (m) glUniform4fv(s.loc("uBolts"), m * 4, &along[0].x);
    return n > 0;
}

void PlanetRenderer::updateLightning(const FrameView& v, const StarSystem& sys, double simTime) {
    double now = v.time;
    double dtw = lastLightningTime_ < 0.0 ? 0.0 : std::clamp(now - lastLightningTime_, 0.0, 0.25);
    lastLightningTime_ = now;
    flashes_.erase(std::remove_if(flashes_.begin(), flashes_.end(), [&](const Flash& f) { return now - f.start > f.dur + 0.5; }),
                   flashes_.end());
    if (getenv("NO_LIGHTNING")) return;
    // The nearest rocky body with weather.
    int bi = -1;
    double bestAlt = 1e300;
    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (!b.alive || !b.atm.clouds || !isRocky(b.type) || b.atm.opaqueDeck) continue;
        double alt = glm::length(v.camPos - sys.bodyPos((int)i)) - b.radius;
        if (alt < bestAlt) { bestAlt = alt; bi = (int)i; }
    }
    if (bi < 0) return;
    const Body& b = sys.bodies[bi];
    if (bestAlt > b.radius * 8.0) return;
    auto it = planets_.find(b.id);
    if (it == planets_.end() || !it->second->cloudsReady || !it->second->macro) return;
    PlanetGpu& pg = *it->second;
    dquat q = b.orientation(simTime);
    dvec3 camB = glm::inverse(q) * (v.camPos - sys.bodyPos(bi));
    dvec3 nadir = glm::normalize(camB);
    double D = glm::length(camB);

    // Find the thunderstorm cells in view every couple of seconds.
    if (stormBody_ != b.id || now - stormScanTime_ > 2.0) {
        stormBody_ = b.id;
        stormScanTime_ = now;
        stormCells_.clear();
        dvec3 e1 = glm::normalize(glm::cross(std::abs(nadir.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), nadir));
        dvec3 e2 = glm::cross(nadir, e1);
        // Around the camera near the ground, the visible cap from higher up.
        double cap = std::min(std::max(std::acos(std::clamp(b.radius / D, 0.0, 1.0)), 350000.0 / b.radius), 1.4);
        std::vector<vec3> dirs;
        const int G = 28;
        for (int y = 0; y < G; y++)
            for (int x = 0; x < G; x++) {
                double u = (x + 0.5) / G * 2.0 - 1.0, w = (y + 0.5) / G * 2.0 - 1.0;
                if (u * u + w * w > 1.0) continue;
                dvec3 d = glm::normalize(nadir * std::cos(cap * std::sqrt(u * u + w * w)) +
                                         glm::normalize(e1 * u + e2 * w + dvec3(1e-12)) * std::sin(cap * std::sqrt(u * u + w * w)));
                dirs.push_back(vec3(d));
            }
        std::vector<vec4> wx;
        // Close by, the storms that stand there; farther off, where the map has them.
        bool one = stormMapBody_ == b.id;
        if (probeWeather(b, dirs, wx, nullptr, nullptr, true))
            for (size_t k = 0; k < wx.size(); k++)
                if (wx[k].w > 0.25f && !(one && glm::length(dvec3(dirs[k]) - stormN_) < stormHalf_)) stormCells_.push_back({dvec3(dirs[k]), wx[k].w});
        if (one && b.type != BodyType::Titan) // (no lightning in methane)
            for (const Storm& s : stormsNow_) {
                double rain = s.look(simTime).rain;
                if (rain > 0.2 && s.anvil) stormCells_.push_back({s.at(simTime, b.radius), (float)rain});
            }
    }
    if (getenv("LIGHTNING_DEBUG") && frame_ % 60 == 0) {
        float imax = 0;
        for (auto& f : flashes_) imax = std::max(imax, flashIntensity(f, now));
        LOGI("lightning: %zu storm cells, %zu flashes (max intensity %.2f), dtw %.3f", stormCells_.size(), flashes_.size(), imax, dtw);
    }
    if (stormCells_.empty() && !getenv("FORCE_FLASH")) return;

    // New flashes, at a rate set by how much storm there is.
    double total = 0, totalNear = 0;
    auto nearW = [&](const StormCell& c) {
        double d = glm::length(c.dirB * b.radius - camB) / 60000.0;
        return c.intensity / (1.0 + d * d);
    };
    for (auto& c : stormCells_) {
        total += c.intensity;
        totalNear += nearW(c);
    }
    double rate = std::min(total * 0.12, 5.0);
    const StormCell* cell = nullptr;
    StormCell forced{};
    bool forceBolt = false;
    if (const char* ff = getenv("FORCE_FLASH")) {
        // Testing: a flash with a bolt this many km ahead every 1.5 s.
        if (now - forceFlashTime_ > 1.5) {
            forceFlashTime_ = now;
            dvec3 fwdB = glm::inverse(q) * (-v.camRot[2]);
            dvec3 hdir = glm::normalize(fwdB - nadir * glm::dot(fwdB, nadir) + dvec3(1e-9));
            forced = {glm::normalize(nadir + hdir * (atof(ff) * 1000.0 / b.radius)), 0.8f};
            cell = &forced;
            forceBolt = true;
        }
    } else if (rnd() < rate * dtw && flashes_.size() < 12) {
        // Where: favour cells near the camera (distant flashes would not show).
        double pick = rnd() * totalNear;
        cell = &stormCells_[0];
        for (auto& c : stormCells_) {
            pick -= nearW(c);
            if (pick <= 0) { cell = &c; break; }
        }
    }
    if (cell) {
        Flash f;
        f.body = b.id;
        dvec3 t1 = glm::normalize(glm::cross(cell->dirB, dvec3(0.3, 0.5, 0.8))), t2 = glm::cross(cell->dirB, t1);
        const double spread = 9000.0;
        dvec3 dir = glm::normalize(cell->dirB + (t1 * (rnd() - 0.5) + t2 * (rnd() - 0.5)) * (spread * 2.0 / b.radius));
        double base = pg.macro->cloudBaseR(dir, b.radius, b.atm.cloudHeight);
        f.posB = dir * (base + b.atm.cloudThickness * (0.2 + 0.5 * rnd()));
        f.start = now;
        f.nStrokes = 1 + (int)(rnd() * 3.99);
        f.dur = 0.1 + 0.4 * rnd();
        for (int k = 0; k < f.nStrokes; k++) f.strokes[k] = (float)(k == 0 ? 0.0 : rnd() * f.dur);
        f.strength = (float)(0.5 + 0.8 * rnd()) * cell->intensity;
        // A bolt to the ground when close enough to see one.
        dvec3 groundDir = glm::normalize(dir + (t1 * (rnd() - 0.5) + t2 * (rnd() - 0.5)) * (3000.0 / b.radius));
        double camDist = glm::length(groundDir * b.radius - camB);
        if ((camDist < 45000.0 && rnd() < 0.6) || forceBolt) {
            double gh = std::max(pg.macro->height(groundDir), 0.0);
            dvec3 top = dir * (base + 150.0), bottom = groundDir * (b.radius + gh);
            std::vector<dvec3> pts = {top, bottom};
            for (int lvl = 0; lvl < 7; lvl++) {
                std::vector<dvec3> next;
                for (size_t k = 0; k + 1 < pts.size(); k++) {
                    dvec3 a = pts[k], c = pts[k + 1];
                    double len = glm::length(c - a);
                    dvec3 m = (a + c) * 0.5;
                    dvec3 axis = glm::normalize(c - a);
                    dvec3 p1 = glm::normalize(glm::cross(axis, dvec3(0.31, 0.72, 0.62))), p2 = glm::cross(axis, p1);
                    m += (p1 * (rnd() - 0.5) + p2 * (rnd() - 0.5)) * (len * 0.45);
                    next.push_back(a);
                    next.push_back(m);
                }
                next.push_back(pts.back());
                pts = next;
            }
            auto addPath = [&](const std::vector<dvec3>& path, float w, float br) {
                for (size_t k = 0; k + 1 < path.size(); k++) {
                    f.bolt.push_back(path[k]);
                    f.bolt.push_back(path[k + 1]);
                    f.boltW.push_back(w);
                    f.boltB.push_back(br);
                }
            };
            addPath(pts, 3.0f, 1.0f);
            for (int k = 0; k < 4; k++) f.light[k] = pts[(size_t)((k + 0.5) / 4.0 * (double)(pts.size() - 1))];
            // Branches forking off the upper part of the channel.
            int nb = 2 + (int)(rnd() * 4.0);
            for (int k = 0; k < nb; k++) {
                size_t at = (size_t)(rnd() * pts.size() * 0.7);
                dvec3 s0 = pts[at];
                dvec3 down = -glm::normalize(s0);
                dvec3 side = glm::normalize(glm::cross(down, dvec3(rnd() - 0.5, rnd() - 0.5, rnd() - 0.5) + dvec3(1e-6)));
                double blen = b.atm.cloudHeight * (0.15 + 0.3 * rnd());
                std::vector<dvec3> br = {s0, s0 + (down * 0.7 + side * 0.7) * blen};
                for (int lvl = 0; lvl < 5; lvl++) {
                    std::vector<dvec3> next;
                    for (size_t j = 0; j + 1 < br.size(); j++) {
                        dvec3 a = br[j], c = br[j + 1];
                        double len = glm::length(c - a);
                        dvec3 axis = glm::normalize(c - a);
                        dvec3 p1 = glm::normalize(glm::cross(axis, dvec3(0.31, 0.72, 0.62))), p2 = glm::cross(axis, p1);
                        next.push_back(a);
                        next.push_back((a + c) * 0.5 + (p1 * (rnd() - 0.5) + p2 * (rnd() - 0.5)) * (len * 0.4));
                    }
                    next.push_back(br.back());
                    br = next;
                }
                addPath(br, 1.6f, 0.45f);
            }
        }
        flashes_.push_back(std::move(f));
    }
}

void PlanetRenderer::renderLightning(Renderer& r, const FrameView& v, const StarSystem& sys, double simTime) {
    std::vector<vec4> segs;
    for (const Flash& f : flashes_) {
        float I = flashIntensity(f, v.time);
        if (I < 0.01f || f.bolt.empty()) continue;
        int bi = -1;
        for (size_t i = 0; i < sys.bodies.size(); i++)
            if (sys.bodies[i].id == f.body) bi = (int)i;
        if (bi < 0) continue;
        const Body& b = sys.bodies[bi];
        dquat q = b.orientation(simTime);
        dvec3 c = sys.bodyPos(bi) - v.camPos;
        for (size_t k = 0; k + 1 < f.bolt.size(); k += 2) {
            dvec3 a = c + q * f.bolt[k], e = c + q * f.bolt[k + 1];
            // Fainter through the haze with distance.
            float fade = (float)std::exp(-glm::length(a) / 40000.0);
            segs.push_back(vec4(vec3(a), f.boltW[k / 2]));
            segs.push_back(vec4(vec3(e), f.boltB[k / 2] * std::min(I, 3.0f) * fade));
        }
    }
    if (segs.empty()) return;
    if (!boltSsbo_) glGenBuffers(1, &boltSsbo_);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, boltSsbo_);
    glBufferData(GL_SHADER_STORAGE_BUFFER, segs.size() * sizeof(vec4), segs.data(), GL_STREAM_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, boltSsbo_);
    if (!emptyVao_) glGenVertexArrays(1, &emptyVao_);
    r.bindSceneFbo();
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GREATER);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    bolt_.use();
    // A hot channel: many times brighter than a sunlit white surface.
    // (Held at night to what an eye still sees as a line, not as a ball of glare.)
    double glare = 15000.0 / PI, most = 60.0 / (W_TO_SCENE * std::max(r.exposure(), 1e-30f));
    bolt_.set("uBoltColor", vec3(0.8f, 0.85f, 1.0f) * (float)(W_TO_SCENE * glare * most / (most + glare)));
    glBindVertexArray(emptyVao_);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)(segs.size() / 2));
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

void PlanetRenderer::renderPrecipitation(Renderer& r, const FrameView& v, const StarSystem& sys, double simTime) {
    int bi = -1;
    for (size_t i = 0; i < sys.bodies.size(); i++)
        if (localWx_.body && sys.bodies[i].id == localWx_.body) bi = (int)i;
    if (bi < 0) return;
    const Body& b = sys.bodies[bi];
    dquat q = b.orientation(simTime);
    dvec3 camB = glm::inverse(q) * (v.camPos - sys.bodyPos(bi));
    dvec3 dirB = glm::normalize(camB);
    float precip = localWx_.w.z;
    bool snow = localWx_.snow;
    bool sand = b.type == BodyType::Desert; // blowing sand, in the thick of a dust storm
    if (sand) precip = (float)smoothstepd(0.45, 0.95, precip);
    if (getenv("FORCE_PRECIP")) precip = 0.8f; // testing
    if (precip < 0.04f || !localWx_.belowBase || getenv("NO_PRECIP")) return;

    // Light on a flake or drop: sun (shaded by the cloud deck) and sky.
    dvec3 sunDir;
    double E = sys.irradiance(b.pos, &sunDir) * W_TO_SCENE;
    double mu = glm::dot(glm::normalize(v.camPos - sys.bodyPos(bi)), sunDir);
    double cover = localWx_.w.x;
    double direct = E * std::max(mu, 0.0) * (1.0 - 0.9 * cover);
    double amb = E * 0.12 * (1.0 - 0.5 * cover) * std::clamp(mu * 4.0 + 0.5, 0.0, 1.0);
    // Drops refract the bright sky above, so they show brighter than the background.
    vec3 light = sand ? b.surf.sandColor * (float)(direct / PI + amb) : snow ? vec3((float)(0.8 * (direct / PI + amb))) : vec3((float)(1.6 * amb + 0.08 * direct / PI));

    if (!emptyVao_) glGenVertexArrays(1, &emptyVao_);
    r.bindSceneFbo();
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GREATER);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    const float box = 40.0f;
    // Integrate the common drift with a smoothed wind, so changes of wind change
    // the particles' speed and slant, never their positions.
    double dtw = lastPrecipTime_ < 0.0 ? 0.0 : std::clamp(v.time - lastPrecipTime_, 0.0, 0.1);
    if (lastPrecipTime_ < 0.0) windSmooth_ = localWx_.windB;
    lastPrecipTime_ = v.time;
    windSmooth_ += (localWx_.windB - windSmooth_) * (1.0 - std::exp(-dtw / 1.5));
    glBindVertexArray(emptyVao_);
    float hail = localWx_.hail > 0.05f ? localWx_.hail : 0.0f, stone = localWx_.hailMm * 0.001f;
    auto draw = [&](int kind, double fall, float streak, float alpha, const vec3& col, int count, dvec3& drift) {
        drift = glm::mod(drift + (-dirB * fall + windSmooth_ * (kind == 2 ? 0.6 : 1.0)) * dtw, dvec3(box));
        precip_.use();
        precip_.set("uBodyRot", mat3(glm::mat3_cast(q)));
        precip_.set("uCamMod", vec3(glm::mod(camB, dvec3(box))));
        precip_.set("uDrift", vec3(drift));
        precip_.set("uUpB", vec3(dirB));
        precip_.set("uWindB", vec3(windSmooth_));
        precip_.set("uFall", (float)fall);
        precip_.set("uBox", box);
        precip_.set("uTime", (float)std::fmod(v.time, 1000.0));
        precip_.set("uStreak", streak);
        precip_.set("uSnow", kind);
        precip_.set("uSize", stone);
        precip_.set("uLight", col);
        precip_.set("uAlpha", alpha);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, count);
    };
    if (sand) draw(3, 0.4, 0.03f, 0.35f, light, (int)(std::min(precip, 1.0f) * 9000.0f), precipDrift_);
    else {
        double fall = (snow ? 1.2 : 9.0) * localWx_.fall;
        // (Slow, fat drops of methane leave short streaks.)
        draw(snow ? 1 : 0, fall, b.type == BodyType::Titan ? 0.06f : 0.05f, snow ? 0.9f : 0.6f, light, (int)(std::min(precip, 1.0f) * (snow ? 26000.0f : 14000.0f)), precipDrift_);
        if (hail > 0) {
            // Terminal speed of a stone, about 14 m/s for a centimetre.
            double vt = 14.0 * std::sqrt(stone / 0.01) * localWx_.fall;
            vec3 ice = vec3((float)(0.85 * (direct / PI + amb)) * 1.2f);
            draw(2, vt, std::max(stone / (float)vt * 2.5f, 0.006f), 1.0f, ice, (int)(hail * 2600.0f), hailDrift_);
        }
    }
    // Where they land.
    double surf = std::max((double)localWx_.ground, localWx_.water), camAlt = glm::length(camB) - b.radius - surf;
    if (!snow && !sand && camAlt < 60.0) {
        splash_.use();
        splash_.set("uDepth", 0);
        r.depthCopy().bind(0);
        splash_.set("uBodyRot", mat3(glm::mat3_cast(q)));
        splash_.set("uUpB", vec3(dirB));
        splash_.set("uGround", (float)-camAlt);
        splash_.set("uWaterRel", localWx_.water > -1e8 ? (float)-camAlt : -1e9f);
        splash_.set("uTime", (float)std::fmod(v.time, 500.0));
        splash_.set("uGravity", (float)(b.gm() / (b.radius * b.radius)));
        auto hits = [&](bool ice, float side, float size, int count, const vec3& col) {
            splash_.set("uBox", side);
            splash_.set("uCamMod", vec3(glm::mod(camB, dvec3((double)side))));
            splash_.set("uHail", ice ? 1 : 0);
            splash_.set("uSize", size);
            splash_.set("uLight", col);
            glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, count);
        };
        hits(false, 36.0f, b.type == BodyType::Titan ? 0.009f : 0.003f, (int)(std::min(precip, 1.0f) * 5000.0f), light * (0.9f * std::min(0.3f + 0.7f * (float)localWx_.fall, 1.0f)));
        if (hail > 0) hits(true, 44.0f, stone, (int)(hail * 2600.0f), vec3((float)(0.85 * (direct / PI + amb))));
    }
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

// One pixel in four, nine or sixteen a frame. At rest all come to the same picture; the fewer,
// the longer it takes to sharpen after a move.
void PlanetRenderer::chooseCloudBlock() {
    // (Timed now and then only: under some drivers the asking takes longer than the clouds.)
    if (!cloudTimer_) glGenQueries(1, &cloudTimer_);
    if (cloudTimed_ && frame_ - cloudTimed_ >= 12u) {
        GLuint done = 0;
        GLuint64 ns = 0;
        glGetQueryObjectuiv(cloudTimer_, GL_QUERY_RESULT_AVAILABLE, &done);
        if (done) {
            glGetQueryObjectui64v(cloudTimer_, GL_QUERY_RESULT, &ns);
            double ms = ns * 1e-6 * cloudTimerBlock_ * cloudTimerBlock_ / 9.0;
            if (ms < 1000.0) cloudMs_ += (ms - cloudMs_) * (cloudMs_ > 0.0 ? 0.35 : 1.0);
            if (getenv("PROFILE")) LOGI("clouds: %.1f ms for every 9th pixel, blocks of %d", ms, cloudTimerBlock_);
            cloudTimed_ = 0;
        }
    }
    int want = fineClouds ? 2 : cloudBlock_ == 2 ? 3 : cloudBlock_;
    if (!fineClouds && frame_ - cloudBlockSince_ > 90u) {
        if (want == 3 && cloudMs_ > 11.0) want = 4;
        else if (want == 4 && cloudMs_ < 8.0) want = 3;
    }
    if (const char* e = getenv("CLOUD_BLOCK")) want = std::clamp(atoi(e), 2, 4); // testing
    if (want != cloudBlock_) cloudBlock_ = want, cloudBlockSince_ = frame_;
}

void PlanetRenderer::ensureCloudTargets(int w, int h) {
    if (w == cloudW_ && h == cloudH_) return;
    cloudW_ = w;
    cloudH_ = h;
    auto pair = [](Framebuffer& fbo, Texture& col, Texture& dist, int tw, int th, GLenum distFmt) {
        col.create2D(tw, th, GL_RGBA16F);
        col.filter(GL_LINEAR, GL_LINEAR);
        col.wrap(GL_CLAMP_TO_EDGE);
        dist.create2D(tw, th, distFmt);
        dist.filter(GL_NEAREST, GL_NEAREST);
        dist.wrap(GL_CLAMP_TO_EDGE);
        fbo.create();
        fbo.attach(GL_COLOR_ATTACHMENT0, col);
        fbo.attach(GL_COLOR_ATTACHMENT1, dist);
        GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, bufs);
        fbo.complete();
    };
    pair(cloudRawFbo_, cloudRawCol_, cloudRawDist_, (w + 1) / 2, (h + 1) / 2, GL_R32F); // (larger blocks use a corner of it)
    cloudRawGlow_.create2D((w + 1) / 2, (h + 1) / 2, GL_RGBA16F);
    cloudRawGlow_.filter(GL_LINEAR, GL_LINEAR);
    cloudRawGlow_.wrap(GL_CLAMP_TO_EDGE);
    cloudRawFbo_.attach(GL_COLOR_ATTACHMENT2, cloudRawGlow_);
    cloudRawFbo_.complete();
    for (int k = 0; k < 2; k++) pair(cloudFbo_[k], cloudCol_[k], cloudDist_[k], w, h, GL_RGBA16F);
    cloudPrev_ = CloudHistory(); // no valid history after a resize
}

void PlanetRenderer::renderAtmospheres(Renderer& r, const FrameView& v, const StarSystem& sys, double simTime) {
    scheduleMacros();
    updateLocalWeather(v, sys, simTime);
    if (int at = localWx_.body ? sys.findById(localWx_.body) : -1; at >= 0)
    {
        dvec3 camBody = glm::inverse(sys.bodies[at].orientation(simTime)) * (v.camPos - sys.bodyPos(at));
        fadeOrography(&sys.bodies[at], camBody, v.time);
        updateOrography(sys, at, camBody, simTime);
    } else fadeOrography(nullptr, dvec3(0.0), v.time);
    if (int at = localWx_.body ? sys.findById(localWx_.body) : -1; at >= 0)
        updateStorms(sys, at, glm::inverse(sys.bodies[at].orientation(simTime)) * (v.camPos - sys.bodyPos(at)), simTime, v.time);
    else stormMapBody_ = 0;
    updateTwisters(v, sys, simTime);
    updateLightning(v, sys, simTime);
    gpuProfile("weather");
    struct Item {
        int idx;
        double dist;
    };
    std::vector<Item> items;
    double pxAngle = 2.0 * std::tan(v.fovY * 0.5) / v.height;
    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (!b.alive || !b.atm.present) continue;
        dvec3 rel = sys.bodyPos((int)i) - v.camPos;
        double d = glm::length(rel);
        double px = (b.radius + b.atm.height) / d / pxAngle;
        if (px < 1.5) continue;
        items.push_back({(int)i, d});
    }
    if (items.empty() || getenv("NO_ATMO")) return;
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.dist > b.dist; });
    r.snapshotDepth();
    r.bindColorOnlyFbo();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_SRC1_COLOR);
    for (auto& it : items) {
        const Body& b = sys.bodies[it.idx];
        const float goneHere = b.id == goneBody ? gone : 0.0f;
        if (goneHere >= 1.0f) continue;
        PlanetGpu& pg = get(b);
        pg.lastFrame = frame_;
        pg.body = b;
        ensureLut(pg, b);
        if (b.atm.clouds && !isRocky(b.type)) updateClouds(r, pg, b, simTime, false);
        dvec3 lightDir(0, 0, 1);
        double E = sys.irradiance(b.pos, &lightDir);
        vec3 lightColor(1.0f);
        double best = 0;
        for (int k : sys.stars()) {
            const Body& s = sys.bodies[k];
            double e = s.luminosity / glm::length2(s.pos - b.pos);
            if (e > best) {
                best = e;
                lightColor = blackbodyColor(s.temperature);
            }
        }
        bool clouds = b.atm.clouds && pg.cloudsReady && !getenv("NO_CLOUDS");
        // Volumetric clouds when near enough for them to matter; far away (and for
        // opaque decks) the cover map is drawn as a layer.
        double camR = glm::length(v.camPos - sys.bodyPos(it.idx));
        // The clouds above the main layer: where they are, and how far they are volumes, being close.
        const bool high = highClouds && clouds && !b.atm.opaqueDeck && isRocky(b.type) && pg.high[pg.cloudFront].id;
        vec2 highR(0.0f), highNear(0.0f);
        float windStrong = 0.0f;
        if (high) {
            double base = b.radius + b.atm.cloudHeight, thick = b.atm.cloudThickness;
            highR = vec2((float)(base + std::min(thick * 0.42, 6000.0)), (float)(base + thick * 1.04));
            for (int k = 0; k < 2; k++) highNear[k] = (float)(1.0 - smoothstepd(2600.0, 4800.0, std::abs(camR - highR[k])));
            dvec3 dirB = glm::normalize(glm::inverse(b.orientation(simTime)) * (v.camPos - sys.bodyPos(it.idx)));
            windStrong = (float)smoothstepd(5.0, 13.0, glm::length(weather::wind(b, dirB, simTime, 1.0)));
        }
        if (clouds) driftClouds(pg, b, glm::inverse(b.orientation(simTime)) * (v.camPos - sys.bodyPos(it.idx)), simTime);
        bool vol = cloudsAreVolumes(pg, b, camR, pxAngle);
        bool flash = false;   // lightning lights up the clouds just now (see uCloudGlow in atmosphere.frag),
        ivec2 glowSub(0);     // seen in this pixel of every block
        if (vol) {
            ensureCloudNoise();
            ensureCloudTargets(v.width, v.height);
            chooseCloudBlock();
            int prev = cloudCur_;
            cloudCur_ = 1 - cloudCur_;
            dmat3 bodyRot = glm::mat3_cast(b.orientation(simTime));
            dvec3 centerRel = sys.bodyPos(it.idx) - v.camPos;
            bool history = cloudPrev_.body == b.id && cloudPrev_.frame + 1 == frame_ && std::abs(simTime - cloudPrev_.time) < 20.0 && !getenv("NO_CLOUD_TAA");
            {
                dquat toB = glm::inverse(b.orientation(simTime));
                dvec3 camB = toB * (v.camPos - sys.bodyPos(it.idx)), sunB = toB * lightDir;
                updateCloudField(pg, b, camB, sunB, simTime);
                if (high && std::max(highNear.x, highNear.y) > 0.0f) updateHighMap(pg, b, camB, sunB, simTime, {highR, highNear, windStrong}, r.noise3DMip());
                else highBody_ = 0;
                gpuProfile("cloud field");
            }
            cloudRawFbo_.bind();
            GLenum bufs[3] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
            glDrawBuffers(3, bufs);
            const int block = cloudBlock_;
            glViewport(0, 0, (cloudW_ + block - 1) / block, (cloudH_ + block - 1) / block);
            static const ivec2 order2[4] = {{0, 0}, {1, 1}, {1, 0}, {0, 1}};
            static const ivec2 order3[9] = {{1, 1}, {0, 2}, {2, 0}, {0, 0}, {2, 2}, {0, 1}, {2, 1}, {1, 0}, {1, 2}};
            static const ivec2 order4[16] = {{0, 0}, {2, 2}, {2, 0}, {0, 2}, {1, 1}, {3, 3}, {3, 1}, {1, 3}, {1, 0}, {3, 2}, {3, 0}, {1, 2}, {0, 1}, {2, 3}, {2, 1}, {0, 3}};
            const ivec2 sub = block == 2 ? order2[frame_ & 3] : block == 3 ? order3[frame_ % 9] : order4[frame_ & 15];
            vec3 drift(0.0f);
            glowSub = sub;
            // Dual-source blend factors with two draw buffers are invalid even when blending is off.
            // (So it stays on, with factors that amount to none: were it off, virgl would not tell
            // the host of the new factors, which are still those of the atmosphere if another planet
            // was drawn just before. The host refuses the draw, and all that ever comes after it:
            // a window black or frozen for good.)
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ZERO);
            cloudVol_.use();
            setAtmoUniforms(cloudVol_, b);
            cloudVol_.set("uTransLUT", 7);
            pg.lut.bind(7);
            cloudVol_.set("uDepth", 0);
            r.depthCopy().bind(0);
            cloudVol_.set("uCenterRel", vec3(sys.bodyPos(it.idx) - v.camPos));
            cloudVol_.set("uSunDir", vec3(lightDir));
            cloudVol_.set("uBodyRot", mat3(glm::mat3_cast(b.orientation(simTime))));
            setWeatherUniforms(cloudVol_, pg, 6, 3, simTime);
            setFieldUniforms(cloudVol_, b.id, 8, 9, 11);
            cloudVol_.set("uFieldReach", 15);
            if (fieldReach_.id) fieldReach_.bind(15);
            setHighMap(cloudVol_, 14);
            setStormUniforms(cloudVol_, b.id, 2);
            cloudVol_.set("uHasHigh", high ? 1 : 0);
            cloudVol_.set("uHighR", highR);
            cloudVol_.set("uHighNear", highNear);
            cloudVol_.set("uWindStrong", windStrong);
            cloudVol_.set("uHigh", 13);
            cloudVol_.set("uHighNext", 12);
            cloudVol_.set("uNoise3D", 5);
            if (high) {
                pg.high[pg.cloudFront].bind(13);
                setNextMap(cloudVol_, "uHighNext", pg, true, 12, simTime);
                r.noise3DMip().bind(5);
            }
            cloudVol_.set("uCloudNoise", 4);
            cloudNoise_.bind(4);
            cloudVol_.set("uCloudR", (float)(b.radius + b.atm.cloudHeight));
            cloudVol_.set("uElevCube", 10);
            pg.elevCube.bind(10);
            cloudVol_.set("uCloudLift", std::max(pg.macro->elevMax + 700.0f - b.atm.cloudHeight, 0.0f));
            cloudVol_.set("uCloudThick", b.atm.cloudThickness);
            cloudVol_.set("uCloudColor", b.atm.cloudColor);
            cloudVol_.set("uTime", (float)std::fmod(simTime, 1.0e6));
            setOroUniforms(cloudVol_, b.id, 1);
            {
                bool fog = oroBody_ == b.id && relief_ && std::max(fogLand_, fogSea_) > 0.02f;
                cloudVol_.set("uFogOn", fog ? 1 : 0);
                if (fog) cloudVol_.set("uFogBand", vec2(relief_->lo - 20.0f, relief_->hi + 200.0f));
            }
            cloudVol_.set("uSteps", 130); // at most: rays end early in cloud
            cloudVol_.set("uDensity", CLOUD_DENSITY);
            cloudVol_.set("uPxAngle", (float)(2.0 * std::tan(v.fovY * 0.5) / v.height));
            cloudVol_.set("uWeatherTexelM", (float)(b.radius * PI * 0.5 / 1024.0));
            flash = setLightning(cloudVol_, b.id, v.time, glm::inverse(b.orientation(simTime)) * (v.camPos - sys.bodyPos(it.idx)), 1.0 / std::max(E, 1e-3), W_TO_SCENE * r.exposure(), true, lightColor);
            cloudVol_.set("uSub", sub);
            cloudVol_.set("uBlock", block);
            // The turns of one pixel (every 4th, 9th or 16th frame) must each come well apart from
            // the last ones, or the pixels of a block settle at different values: a mesh.
            cloudVol_.set("uJitter", (float)glm::fract((double)(frame_ % 4096) * (block == 4 ? (5.0 + 0.61803399) / 16.0 : 0.61803399)));
            {
                vec3 evo[4];
                for (int k = 0; k < 4; k++) evo[k] = vec3(pg.evo[k]);
                cloudVol_.setArr("uEvo", evo, 4);
                cloudVol_.set("uCloudOffset", vec3(pg.cloudOffset));
                setHighDrift(cloudVol_, pg);
                drift = vec3(pg.lastDrift);
            }
            bool shafts = localWx_.body == b.id && b.type != BodyType::Desert && !getenv("NO_PRECIP");
            {
                int nt = 0;
                vec4 A[4], B[4], C[4];
                if (localWx_.body == b.id)
                    for (const Twister& t : twisters_) {
                        if (nt == 4 || t.distance > 70000.0) break;
                        A[nt] = vec4(vec3(t.dirB * t.foot), (float)t.r0);
                        B[nt] = vec4((float)t.rTop, (float)t.height, (float)t.turns, (float)t.grow);
                        C[nt++] = vec4(vec3(t.lean), t.kind == weather::Vortex::DustDevil ? 2.0f
                                                    : t.kind == weather::Vortex::Waterspout || pg.macro->overSea(t.dirB) ? 1.0f : 0.0f);
                    }
                cloudVol_.set("uTwCount", nt);
                if (nt) {
                    cloudVol_.setArr("uTwA", A, nt);
                    cloudVol_.setArr("uTwB", B, nt);
                    cloudVol_.setArr("uTwC", C, nt);
                    cloudVol_.set("uTwDust", b.type == BodyType::Desert ? b.surf.sandColor : b.surf.rockColor * 0.7f);
                }
            }
            cloudVol_.set("uPrecip", shafts ? 1 : 0);
            setCloudShadowUniforms(cloudVol_, b.id);
            cloudVol_.set("uSnowShafts", localWx_.snow ? 1 : 0);
            cloudVol_.set("uRainWindB", vec3(localWx_.windMeanB)); // gusts would make whole shafts sway
            cloudVol_.set("uRainFall", (float)((localWx_.snow ? 1.5 : 8.0) * localWx_.fall));
            bool timed = !cloudTimed_ && frame_ % 16 == 0;
            if (timed) {
                cloudTimed_ = frame_;
                cloudTimerBlock_ = block;
                glBeginQuery(GL_TIME_ELAPSED, cloudTimer_);
            }
            r.drawFullscreen();
            if (timed) glEndQuery(GL_TIME_ELAPSED);
            gpuProfile("clouds");
            // The full picture.
            cloudFbo_[cloudCur_].bind();
            glDrawBuffers(2, bufs);
            glViewport(0, 0, cloudW_, cloudH_);
            cloudResolve_.use();
            cloudResolve_.set("uDepth", 0);
            r.depthCopy().bind(0);
            cloudResolve_.set("uRawCol", 1);
            cloudRawCol_.bind(1);
            cloudResolve_.set("uRawDist", 4);
            cloudRawDist_.bind(4);
            cloudResolve_.set("uPrevCol", 2);
            cloudCol_[prev].bind(2);
            cloudResolve_.set("uPrevInfo", 3);
            cloudDist_[prev].bind(3);
            cloudResolve_.set("uSub", sub);
            cloudResolve_.set("uBlock", block);
            cloudResolve_.set("uHistory", history ? 1 : 0);
            cloudResolve_.set("uPrevViewProj", cloudPrev_.viewProj);
            {
                // Where things were as seen from the camera then, from where they are now. (By way of
                // the planet's centre, thousands of kilometres off, single precision is half a metre
                // out: with time paused by the same half metre every frame, and the picture creeps.)
                dmat3 toPrev = cloudPrev_.bodyRot * glm::transpose(bodyRot);
                cloudResolve_.set("uToPrev", mat3(toPrev));
                cloudResolve_.set("uPrevShift", vec3(cloudPrev_.centerRel - toPrev * centerRel + cloudPrev_.bodyRot * dvec3(drift)));
            }
            r.drawFullscreen();
            gpuProfile("cloud resolve");
            cloudPrev_.body = b.id;
            cloudPrev_.frame = frame_;
            cloudPrev_.time = simTime;
            cloudPrev_.viewProj = v.viewProj;
            cloudPrev_.bodyRot = bodyRot;
            cloudPrev_.centerRel = centerRel;
            r.bindColorOnlyFbo();
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_SRC1_COLOR);
        }
        // The haze grid takes the same uniforms as the pass itself.
        auto setAll = [&](Shader& atmo_) {
            setAtmoUniforms(atmo_, b);
            atmo_.set("uTransLUT", 7);
            pg.lut.bind(7);
            atmo_.set("uDepth", 0);
            r.depthCopy().bind(0);
            atmo_.set("uCenterRel", vec3(sys.bodyPos(it.idx) - v.camPos));
            atmo_.set("uSunDir", vec3(lightDir));
            atmo_.set("uSunColor", lightColor);
            atmo_.set("uSunIrr", (float)(E * W_TO_SCENE));
            atmo_.set("uGone", goneHere);
            atmo_.set("uBodyRot", mat3(glm::mat3_cast(b.orientation(simTime))));
            atmo_.set("uVolClouds", vol ? 1 : 0);
            {
                // The clouds above the main layer, and dust.
                atmo_.set("uHasHigh", high ? 1 : 0);
                atmo_.set("uHigh", 13);
                pg.high[pg.cloudFront].bind(13);
                atmo_.set("uHighNext", 2);
                if (high) setNextMap(atmo_, "uHighNext", pg, true, 2, simTime);
                atmo_.set("uCloudNoise", 4);
                if (high || clouds) cloudNoise_.bind(4);
                vec3 evo[4];
                for (int k = 0; k < 4; k++) evo[k] = vec3(pg.evo[k]);
                atmo_.setArr("uEvo", evo, 4);
                atmo_.set("uHighR", highR);
                atmo_.set("uHighNear", highNear);
                atmo_.set("uHighDrift", vec3(pg.cloudOffset));
                setHighDrift(atmo_, pg);
                atmo_.set("uWindStrong", windStrong);
                setOroUniforms(atmo_, b.id, 1);
                // Damp air is hazy, dry air clear.
                double target = localWx_.body == b.id ? glm::mix(0.5, 2.3, smoothstepd(0.3, 0.97, localWx_.humidity)) : 1.0;
                hazeHumid_ += (float)((target - hazeHumid_) * 0.04);
                atmo_.set("uHazeHumid", b.surf.liquid == 1 && localWx_.body == b.id ? hazeHumid_ : 1.0f);
                bool dusty = b.type == BodyType::Desert && clouds;
                atmo_.set("uDusty", dusty ? 1.1e-3f : 0.0f);
                atmo_.set("uDustCol", glm::min(b.surf.sandColor * 1.25f, vec3(0.95f)));
                atmo_.set("uDustH", (float)std::clamp(b.atm.scaleHeightR * 0.35, 1500.0, 9000.0));
            }
            {
                dvec3 camBody = glm::inverse(b.orientation(simTime)) * (v.camPos - sys.bodyPos(it.idx));
                setShadowUniforms(atmo_, b.id, camBody, sunAngularRadius(sys, b));
                setCloudShadowUniforms(atmo_, b.id);
                setEclipses(atmo_, sys, it.idx, simTime);
            }
            {
                setLightning(atmo_, b.id, v.time, glm::inverse(b.orientation(simTime)) * (v.camPos - sys.bodyPos(it.idx)), 1.0 / std::max(E, 1e-3), W_TO_SCENE * r.exposure(), true, lightColor);
                atmo_.set("uGlowBlock", vol && flash ? cloudBlock_ : 0);
                atmo_.set("uGlowSub", glowSub);
                atmo_.set("uCloudGlow", 17);
                if (vol) cloudRawGlow_.bind(17);
                setStormUniforms(atmo_, b.id, 16);
            }
            atmo_.set("uCloudVol", 8);
            atmo_.set("uCloudDist", 9);
            if (vol) {
                cloudCol_[cloudCur_].bind(8);
                cloudDist_[cloudCur_].bind(9);
            }
            atmo_.set("uHasClouds", clouds ? 1 : 0);
            atmo_.set("uCloudR", (float)(b.radius + b.atm.cloudHeight));
            atmo_.set("uElevCube", 10);
            atmo_.set("uHasElev", pg.macro && pg.uploaded ? 1 : 0);
            if (pg.macro && pg.uploaded) pg.elevCube.bind(10);
            atmo_.set("uCloudThick", b.atm.cloudThickness);
            atmo_.set("uCloudColor", b.atm.cloudColor);
            atmo_.set("uOpaqueDeck", b.atm.opaqueDeck ? 1 : 0);
            atmo_.set("uClouds", 6);
            if (clouds) pg.cloudTex().bind(6);
            atmo_.set("uCloudsNext", 3);
            atmo_.set("uWeatherMix", 0.0f);
            if (clouds) setNextMap(atmo_, "uCloudsNext", pg, false, 3, simTime);
            atmo_.set("uNoise3D", 5);
            r.noise3DMip().bind(5);
            atmo_.set("uTime", (float)std::fmod(simTime, 10000.0));
            atmo_.set("uSteps", getenv("ATMO_STEPS") ? atoi(getenv("ATMO_STEPS")) : 32);
            atmo_.set("uAtmoDebug", getenv("ATMO_ONLY") ? 1 : 0);
        };
        if (clouds) ensureCloudNoise(); // (binds a program and a texture: before the passes below)
        // Inside the air: haze once on a coarse grid instead of for every pixel.
        const ivec3 G(200, 112, 40);
        // (From space as well, while the planet is large on the screen.)
        const bool outer = camR >= b.radius + b.atm.height;
        bool grid = (!outer || std::asin(b.radius / camR) / pxAngle > 300.0) && !getenv("NO_HAZE_GRID");
        float hazeFar = (float)(std::sqrt(2.0 * b.radius * b.atm.height + b.atm.height * b.atm.height) * 2.0);
        if (grid) {
            if (!hazeL_.id) {
                hazeL_.create3D(G.x, G.y, G.z, GL_RGBA16F);
                hazeT_.create3D(G.x, G.y, G.z, GL_RGBA16F);
                for (Texture* t : {&hazeL_, &hazeT_}) {
                    t->filter(GL_LINEAR, GL_LINEAR);
                    t->wrap(GL_CLAMP_TO_EDGE);
                }
            }
            haze_.use();
            setAll(haze_);
            haze_.set("uHazeFar", hazeFar);
            haze_.set("uHazeOuter", outer ? 1 : 0);
            haze_.set("uHazeSoft", (float)(2.0 * std::tan(v.fovY * 0.5) / G.y * 1.6));
            haze_.set("uGrid", G);
            glBindImageTexture(0, hazeL_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA16F);
            glBindImageTexture(1, hazeT_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA16F);
            glDispatchCompute((G.x + 7) / 8, (G.y + 7) / 8, 1);
            glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
            gpuProfile("haze grid");
        }
        atmo_.use();
        setAll(atmo_);
        // (The size of a cell of the grid, where it is used from space.)
        atmo_.set("uHazeSoft", grid && outer ? (float)(2.0 * std::tan(v.fovY * 0.5) / G.y) : 0.004f);
        atmo_.set("uHazeOuter", outer ? 1 : 0);
        atmo_.set("uHazeOn", grid ? 1 : 0);
        atmo_.set("uHazeL", 14);
        atmo_.set("uHazeT", 15);
        if (grid) {
            hazeL_.bind(14);
            hazeT_.bind(15);
        }
        atmo_.set("uHazeFar", hazeFar);
        r.drawFullscreen();
        gpuProfile("atmosphere");
    }
    glDisable(GL_BLEND);
    r.bindSceneFbo();
}


void PlanetRenderer::checkSeams(const Body& b, int show) {
    auto it = planets_.find(b.id);
    if (it == planets_.end() || !it->second->macro || lastDraw_.empty()) return;
    const PlanetMacro& m = *it->second->macro;
    std::vector<float> all((size_t)65 * 65 * POOL * 4);
    std::vector<vec2> wat((size_t)65 * 65 * POOL);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    poolP_.bind(0);
    glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA, GL_FLOAT, all.data());
    poolW_.bind(1);
    glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_RG, GL_FLOAT, wat.data());
    const double R = b.radius;
    struct Vert {
        TerrainNode* n;
        dvec3 d;
        double top; // displayed height (m): ground or water
        float h, w;
    };
    // Vertices on chunk edges, by place (to a tenth of a metre).
    std::map<std::array<int64_t, 3>, std::vector<Vert>> at;
    for (TerrainNode* n : lastDraw_) {
        if (n->layer < 0) continue;
        for (int j = 0; j < 65; j++)
            for (int i = 0; i < 65; i += (j == 0 || j == 64) ? 1 : 64) {
                size_t k = ((size_t)n->layer * 65 + j) * 65 + i;
                dvec3 d = cubeToSphere(n->face, n->a0 + n->size * i / 64.0, n->b0 + n->size * j / 64.0);
                dvec3 p = n->dir0 * R + dvec3(all[k * 4], all[k * 4 + 1], all[k * 4 + 2]);
                at[{(int64_t)std::llround(d.x * R * 10.0), (int64_t)std::llround(d.y * R * 10.0), (int64_t)std::llround(d.z * R * 10.0)}].push_back(
                    {n, d, glm::length(p) - R, all[k * 4 + 3], wat[k].x});
            }
    }
    struct Step {
        double d;
        Vert a, b;
    };
    std::map<std::pair<TerrainNode*, TerrainNode*>, Step> worst;
    size_t shared = 0;
    for (auto& [key, v] : at)
        for (size_t i = 0; i < v.size(); i++)
            for (size_t j = i + 1; j < v.size(); j++) {
                if (v[i].n == v[j].n) continue;
                shared++;
                double d = std::abs(v[i].top - v[j].top);
                auto pr = std::minmax(v[i].n, v[j].n);
                auto [w, fresh] = worst.try_emplace({pr.first, pr.second}, Step{d, v[i], v[j]});
                if (!fresh && d > w->second.d) w->second = {d, v[i], v[j]};
            }
    std::vector<Step> s;
    int same = 0, big = 0;
    const Step* twin = nullptr; // the worst between two chunks of one size
    for (auto& [k, w] : worst) {
        double texel = std::max(k.first->size, k.second->size) * 0.25 * PI * R / 64.0;
        if (k.first->level == k.second->level && w.d > 0.05) {
            same++;
            if (!twin || w.d > twin->d) twin = &w;
        }
        if (w.d > 1.5 * texel + 2.0) big++; // more than the skirts hide
        s.push_back(w);
        s.back().d /= texel + 2.0;
    }
    std::sort(s.begin(), s.end(), [](const Step& a, const Step& b) { return a.d > b.d; });
    LOGI("seams: %zu chunks, %zu shared vertices, %zu edges; %d edges with steps beyond their skirts, %d between chunks of the same size", lastDraw_.size(), shared,
         worst.size(), big, same);
    if (twin) s.insert(s.begin(), *twin);
    for (int k = 0; k < std::min(show, (int)s.size()); k++) {
        const Step& w = s[k];
        if (w.d < 0.2 && !(twin && k == 0)) break;
        auto tex = [&](TerrainNode* n) { return n->size * 0.25 * PI * R / 64.0; };
        auto rivers = [&](TerrainNode* n) {
            std::vector<GpuRiverSeg> r;
            m.chunkRivers(n->face, n->a0, n->a0 + n->size, n->b0, n->b0 + n->size, tex(n), n->dir0, R, r);
            return r.size();
        };
        LOGI("  step %.1f m at lat %.5f lon %.5f: texel %.1f m shows %.1f (ground %.1f water %.1f, %zu river bits), texel %.1f m shows %.1f (ground %.1f water %.1f, %zu)",
             std::abs(w.a.top - w.b.top), std::asin(w.a.d.z) * 180.0 / PI, std::atan2(w.a.d.y, w.a.d.x) * 180.0 / PI, tex(w.a.n), w.a.top, w.a.h,
             w.a.w, rivers(w.a.n), tex(w.b.n), w.b.top, w.b.h, w.b.w, rivers(w.b.n));
    }
}

void PlanetRenderer::validate(const Body& b) {
    auto it = planets_.find(b.id);
    if (it == planets_.end() || !it->second->macro) return;
    const PlanetMacro& m = *it->second->macro;
    std::vector<float> all((size_t)65 * 65 * POOL * 4);
    poolP_.bind(0);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA, GL_FLOAT, all.data());
    double R = b.radius;
    int bad = 0;
    for (TerrainNode* n : lastDraw_) {
        if (n->layer < 0) continue;
        double worst = 0;
        int wi = 0, wj = 0;
        vec4 wv(0);
        dvec3 we(0);
        for (int j = 0; j < 65; j += 4)
            for (int i = 0; i < 65; i += 4) {
                const float* px = &all[(((size_t)n->layer * 65 + j) * 65 + i) * 4];
                double a = n->a0 + n->size * i / 64.0, bb = n->b0 + n->size * j / 64.0;
                dvec3 d = cubeToSphere(n->face, a, bb);
                double h = px[3];
                dvec3 expect = n->dir0 * h + (d - n->dir0) * (R + h);
                dvec3 got(px[0], px[1], px[2]);
                double err = glm::length(got - expect);
                // Lifting to water level moves vertices radially; ignore that part.
                double radial = glm::dot(got - expect, d);
                err = glm::length((got - expect) - d * radial);
                if (err > worst) {
                    worst = err;
                    wi = i;
                    wj = j;
                    wv = vec4(px[0], px[1], px[2], px[3]);
                    we = expect;
                }
            }
        // Lone spikes: a vertex far above everything three cells away on all sides.
        // Prints the GPU and CPU profile across the worst one of the chunk.
        if (getenv("SPIKE_DEBUG")) {
            float texel = (float)(n->size * 0.25 * PI * R / 64.0);
            auto H = [&](int i, int j) { return all[(((size_t)n->layer * 65 + j) * 65 + i) * 4 + 3]; };
            float best = 0;
            int bi = 0, bj = 0;
            for (int j = 3; j < 62; j++)
                for (int i = 3; i < 62; i++) {
                    float hi = -1e9f;
                    for (int k = -3; k <= 3; k++)
                        hi = std::max({hi, H(i + k, j - 3), H(i + k, j + 3), H(i - 3, j + k), H(i + 3, j + k)});
                    if (H(i, j) - hi > best) { best = H(i, j) - hi; bi = i; bj = j; }
                }
            if (best > 1.5f * texel) {
                std::ostringstream g, c;
                for (int k = -3; k <= 3; k++) {
                    dvec3 d = cubeToSphere(n->face, n->a0 + n->size * (bi + k) / 64.0, n->b0 + n->size * bj / 64.0);
                    g << " " << (int)H(bi + k, bj);
                    c << " " << (int)m.height(d, nullptr, texel, 99);
                }
                LOGI("spike L%d f%d (%d,%d) at (%d,%d): %.0f m high, texel %.1f m; gpu%s; cpu%s", n->level, n->face, n->x, n->y, bi, bj, best, texel,
                     g.str().c_str(), c.str().c_str());
            }
        }
        // Height check against the CPU terrain function.
        double hw = 0;
        int hi = 0, hj = 0;
        float texelM = (float)(n->size * 0.25 * PI * R / 64.0);
        double hg = 0, hc = 0;
        for (int j = 0; j < 65; j += 2)
            for (int i = 0; i < 65; i += 2) {
                const float* px = &all[(((size_t)n->layer * 65 + j) * 65 + i) * 4];
                double a = n->a0 + n->size * i / 64.0, bb = n->b0 + n->size * j / 64.0;
                dvec3 d = cubeToSphere(n->face, a, bb);
                double hcpu;
                if (getenv("GEN_DEBUG") && atoi(getenv("GEN_DEBUG")) == 1) {
                    vec4 a0, a1;
                    m.sample(d, a0, a1);
                    hcpu = a0.x;
                } else {
                    int gd = getenv("GEN_DEBUG") ? atoi(getenv("GEN_DEBUG")) : 0;
                    if (gd >= 200) {
                        sh::OctaveSet o;
                        sh::computeOctaves(d, o);
                        if (gd >= 300) hcpu = sh::craterHeight(o, m.shape, gd - 300, gd - 299, texelM).x;
                        else {
                            vec3 c = o.base[gd - 200] + o.frac[gd - 200];
                            hcpu = c.x + c.y + c.z;
                        }
                    } else {
                        hcpu = m.height(d, nullptr, texelM, gd >= 100 ? gd - 100 : 99);
                    }
                }
                double e = std::abs(hcpu - px[3]);
                if (e > hw) { hw = e; hi = i; hj = j; hg = px[3]; hc = hcpu; }
            }
        if (hw > (getenv("VAL_TOL") ? atof(getenv("VAL_TOL")) : 15.0)) {
            if (bad < 12)
                LOGW("chunk f%d L%d (%d,%d): height error %.1f m at texel (%d,%d): gpu %.1f cpu %.1f", n->face, n->level, n->x, n->y, hw, hi, hj, hg, hc);
            if (getenv("SPIKE_DEBUG")) {
                std::ostringstream g, c;
                for (int k = std::max(hi - 4, 0); k <= std::min(hi + 4, 64); k++) {
                    dvec3 d = cubeToSphere(n->face, n->a0 + n->size * k / 64.0, n->b0 + n->size * hj / 64.0);
                    g << " " << (int)all[(((size_t)n->layer * 65 + hj) * 65 + k) * 4 + 3];
                    c << " " << (int)m.height(d, nullptr, texelM, 99);
                }
                LOGI("  mismatch gpu%s; cpu%s", g.str().c_str(), c.str().c_str());
            }
            bad++;
        }
        if (worst > 5.0) {
            if (bad < 12)
                LOGW("chunk f%d L%d (%d,%d) layer %d: horizontal error %.1f m at texel (%d,%d): got (%.1f %.1f %.1f h %.1f) expect (%.1f %.1f %.1f)",
                     n->face, n->level, n->x, n->y, n->layer, worst, wi, wj, wv.x, wv.y, wv.z, wv.w, we.x, we.y, we.z);
            bad++;
        }
    }
    // Pool ownership consistency.
    int ownerMismatch = 0, dup = 0;
    std::unordered_map<int, TerrainNode*> seen;
    std::function<void(TerrainNode*)> walk = [&](TerrainNode* n) {
        if (n->layer >= 0) {
            if (owner_[n->layer] != n) ownerMismatch++;
            if (seen.count(n->layer)) dup++;
            seen[n->layer] = n;
        }
        for (auto& c : n->child)
            if (c) walk(c.get());
    };
    for (auto& [id, pg] : planets_)
        for (auto& r : pg->roots)
            if (r) walk(r.get());
    LOGI("validated %zu chunks, %d bad; owner mismatches %d, duplicate layers %d", lastDraw_.size(), bad, ownerMismatch, dup);
}
