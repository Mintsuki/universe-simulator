#include "render/galaxy_renderer.h"
#include "core/log.h"
#include <algorithm>

bool GalaxyRenderer::init(Renderer& r) {
    bool ok = true;
    ok &= cube_.loadGraphics("post/fullscreen.vert", "galaxy/galaxy_cube.frag");
    ok &= sky_.loadGraphics("post/fullscreen.vert", "galaxy/sky.frag");
    ok &= volume_.loadGraphics("galaxy/galaxy_quad.vert", "galaxy/galaxy_volume.frag");
    ok &= sprite_.loadGraphics("galaxy/galaxy_sprite.vert", "galaxy/galaxy_sprite.frag");
    ok &= composite_.loadGraphics("post/fullscreen.vert", "post/composite.frag");
    ok &= bake_.loadCompute("galaxy/galaxy_bake.comp");
    for (auto& c : cubes_) c.createCube(cubeSize_, GL_RGBA16F);
    cubeFbo_.create();

    glGenVertexArrays(1, &spriteVao_);
    glGenBuffers(1, &spriteVbo_);
    glBindVertexArray(spriteVao_);
    glBindBuffer(GL_ARRAY_BUFFER, spriteVbo_);
    const int stride = 27 * sizeof(float);
    int offs[] = {0, 3, 7, 11, 15, 19, 23};
    int sizes[] = {3, 4, 4, 4, 4, 4, 4};
    for (int i = 0; i < 7; i++) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, stride, (void*)(intptr_t)(offs[i] * sizeof(float)));
        glVertexAttribDivisor(i, 1);
    }
    glBindVertexArray(0);
    return ok;
}

void GalaxyRenderer::reload() {
    cube_.reload();
    sky_.reload();
    volume_.reload();
    sprite_.reload();
    composite_.reload();
    bake_.reload();
    baked_.clear();
    cubeGalaxy_ = 0;
    haveFront_ = false;
}

GalaxyRenderer::Baked& GalaxyRenderer::bakedFor(Renderer& r, const Galaxy& g) {
    auto it = baked_.find(g.id);
    if (it != baked_.end()) {
        it->second->lastUsed = frameNo_;
        return *it->second;
    }
    if (baked_.size() >= 6) {
        auto oldest = baked_.begin();
        for (auto i = baked_.begin(); i != baked_.end(); ++i)
            if (i->second->lastUsed < oldest->second->lastUsed) oldest = i;
        baked_.erase(oldest);
    }
    auto b = std::make_unique<Baked>();
    ivec3 size;
    bool disk = g.type == GalaxyType::Spiral || g.type == GalaxyType::Barred || g.type == GalaxyType::Lenticular;
    if (disk) {
        float zmax = (float)std::max(g.diskHeight * 12.0, g.bulgeRadius * g.axes.z * 4.5);
        b->extent = vec3(1.25f, 1.25f, zmax);
        size = ivec3(320, 320, 40);
    } else if (g.type == GalaxyType::Elliptical) {
        b->extent = vec3(1.15f) * g.axes;
        size = ivec3(128, 128, 128);
    } else {
        b->extent = vec3(1.2f, 1.2f, 0.75f);
        size = ivec3(192, 192, 96);
    }
    b->vol.create3D(size.x, size.y, size.z, GL_RGBA16F);
    b->vol.wrap(GL_CLAMP_TO_EDGE);
    bake_.use();
    setGalaxyUniforms(bake_, g);
    r.noise3D().bind(5);
    bake_.set("uSize", size);
    bake_.set("uExtent", b->extent);
    glBindImageTexture(0, b->vol.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    glDispatchCompute((size.x + 7) / 8, (size.y + 7) / 8, (size.z + 1) / 2);
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    b->lastUsed = frameNo_;
    auto& ref = *b;
    baked_[g.id] = std::move(b);
    return ref;
}

void GalaxyRenderer::setGalaxyUniforms(Shader& s, const Galaxy& g) {
    s.set("gType", (int)g.type);
    s.set("gRadiusLy", (float)g.radius);
    s.set("gArms", g.arms);
    s.set("gPitchTan", (float)std::tan(g.pitch));
    s.set("gArmSharp", (float)g.armSharp);
    s.set("gArmStrength", (float)g.armStrength);
    s.set("gArmStart", (float)g.armStart);
    s.set("gDiskScale", (float)g.diskScale);
    s.set("gDiskHeight", (float)g.diskHeight);
    s.set("gBulgeRadius", (float)g.bulgeRadius);
    s.set("gBulgeAmp", (float)g.bulgeAmp);
    s.set("gBarLength", (float)g.barLength);
    s.set("gSersicN", (float)g.sersicN);
    s.set("gDust", (float)g.dust);
    s.set("gTwist", (float)g.twist);
    s.set("gAxes", g.axes);
    s.set("gClumpCount", g.clumpCount);
    if (g.clumpCount > 0) s.setArr("gClumps", g.clumps, g.clumpCount);
    s.set("gColorBulge", g.colorBulge);
    s.set("gColorDisk", g.colorDisk);
    s.set("gColorYoung", g.colorYoung);
    s.set("gStarNorm", (float)g.starNorm);
    uint32_t ns = g.noiseSeed;
    s.set("gNoiseOffset", vec3((float)(ns & 1023) / 64.0f, (float)((ns >> 10) & 1023) / 64.0f, (float)((ns >> 20) & 1023) / 64.0f));
    s.set("uNoise3D", 5);
}

void GalaxyRenderer::renderCubeFace(Renderer& r, const Galaxy& g, int face) {
    Baked& bk = bakedFor(r, g);
    int back = 1 - front_;
    cubeFbo_.attach(GL_COLOR_ATTACHMENT0, cubes_[back], 0, face);
    glViewport(0, 0, cubeSize_, cubeSize_);
    cube_.use();
    setGalaxyUniforms(cube_, g);
    r.noise3D().bind(5);
    cube_.set("uFace", face);
    cube_.set("uFaceSize", cubeSize_);
    cube_.set("uCamGal", toF(backCamLy / g.radius));
    cube_.set("uWorldToGal", mat3(backWorldToGal));
    cube_.set("uEmitStart", (float)(emitStartLy / g.radius));
    cube_.set("uGain", 1.0f);
    cube_.set("uGalVol", 6);
    cube_.set("uGalExtent", bk.extent);
    bk.vol.bind(6);
    r.drawFullscreen();
}

void GalaxyRenderer::render(Renderer& r, const FrameView& v, Universe& u, const Galaxy* host) {
    frameNo_++;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    // --- Host galaxy background (cached cubemap, refreshed progressively) ---
    if (host) {
        dvec3 camLy = host->toLocalLy(v.camPos);
        double moved = glm::length(camLy - cubeCamLy);
        double thresh = std::clamp(glm::length(camLy) * 0.01, 25.0, 3000.0);
        bool stale = cubeGalaxy_ != host->id || moved > thresh;
        if (nextFace_ >= 6 && stale) {
            backCamLy = camLy;
            backGalaxy_ = host->id;
            backWorldToGal = glm::mat3_cast(glm::inverse(host->orient));
            nextFace_ = 0;
        }
        bool immediate = !haveFront_ || cubeGalaxy_ != host->id;
        if (nextFace_ < 6) {
            GLint prevFbo;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
            int facesThisFrame = immediate ? 6 : 1;
            for (int i = 0; i < facesThisFrame && nextFace_ < 6; i++) renderCubeFace(r, *host, nextFace_++);
            if (nextFace_ >= 6) {
                front_ = 1 - front_;
                haveFront_ = true;
                cubeGalaxy_ = backGalaxy_;
                cubeCamLy = backCamLy;
            }
            glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
            glViewport(0, 0, v.width, v.height);
        }
        if (haveFront_ && cubeGalaxy_ == host->id) {
            sky_.use();
            sky_.set("uSky", 0);
            sky_.set("uSkyGain", gain);
            cubes_[front_].bind(0);
            r.drawFullscreen();
        }
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);

    // --- Other galaxies: volume for big ones on screen, sprites for the rest ---
    const auto& nearby = u.nearby();
    double pxAngle = 2.0 * std::tan(v.fovY * 0.5) / v.height;
    std::vector<const Galaxy*> volumes;
    for (auto* g : nearby) {
        if (host && g->id == host->id) continue;
        double d = glm::length(v.camPos - g->pos) / units::LY;
        double ang = g->radius / std::max(d, 1.0);
        if (ang > 0.045) volumes.push_back(g);
    }
    std::sort(volumes.begin(), volumes.end(), [&](const Galaxy* a, const Galaxy* b) {
        return glm::length2(v.camPos - a->pos) < glm::length2(v.camPos - b->pos);
    });
    if (volumes.size() > 4) volumes.resize(4);

    // Rebuild the sprite buffer when the neighbourhood or anchor changes.
    double anchorDist = glm::length(v.camPos - spriteAnchor_) / units::LY;
    if (nearby.data() != (const void*)lastNearbyPtr_ || nearby.size() != lastNearbySize_ || anchorDist > 2e5) {
        lastNearbyPtr_ = nearby.data();
        lastNearbySize_ = nearby.size();
        spriteAnchor_ = v.camPos;
        std::vector<float> data;
        data.reserve(nearby.size() * 27);
        for (auto* g : nearby) {
            dvec3 c = (g->pos - spriteAnchor_) / units::LY;
            float f[27] = {(float)c.x, (float)c.y, (float)c.z,
                           (float)g->orient.x, (float)g->orient.y, (float)g->orient.z, (float)g->orient.w,
                           (float)g->radius, (float)(int)g->type, (float)g->arms, (float)std::tan(g->pitch),
                           (float)g->armStart, (float)g->diskScale, (float)g->bulgeRadius, (float)g->bulgeAmp,
                           g->axes.x, g->axes.y, g->axes.z, (float)g->sersicN,
                           g->colorDisk.r, g->colorDisk.g, g->colorDisk.b, (float)g->starNorm,
                           g->colorBulge.r, g->colorBulge.g, g->colorBulge.b, (float)(g->noiseSeed % 1000) * 0.016f};
            data.insert(data.end(), f, f + 27);
        }
        spriteSrc_.assign(nearby.begin(), nearby.end());
        spriteCount_ = (int)nearby.size();
        glBindBuffer(GL_ARRAY_BUFFER, spriteVbo_);
        glBufferData(GL_ARRAY_BUFFER, data.size() * sizeof(float), data.data(), GL_DYNAMIC_DRAW);
    }

    if (spriteCount_ > 0) {
        sprite_.use();
        dvec3 ca = (v.camPos - spriteAnchor_) / units::LY;
        sprite_.set("uCamAnchor", toF(ca));
        sprite_.set("uGain", gain);
        sprite_.set("uNoise3D", 5);
        r.noise3D().bind(5);
        glBindVertexArray(spriteVao_);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, spriteCount_);
        glBindVertexArray(0);
    }

    int hw = std::max(v.width / 2, 1), hh = std::max(v.height / 2, 1);
    GLint sceneFbo = 0;
    if (!volumes.empty()) {
        if (half_.w != hw || half_.h != hh) {
            half_.create2D(hw, hh, GL_RGBA16F);
            halfFbo_.create();
            halfFbo_.attach(GL_COLOR_ATTACHMENT0, half_);
        }
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &sceneFbo);
        halfFbo_.bind();
        glViewport(0, 0, hw, hh);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    for (auto* g : volumes) {
        Baked& bk = bakedFor(r, *g);
        volume_.use();
        volume_.set("uGalVol", 6);
        volume_.set("uGalExtent", bk.extent);
        bk.vol.bind(6);
        volume_.set("uInvTarget", vec2(1.0f / hw, 1.0f / hh));
        setGalaxyUniforms(volume_, *g);
        r.noise3D().bind(5);
        dvec3 camGal = g->toLocalLy(v.camPos) / g->radius;
        volume_.set("uCamGal", toF(camGal));
        volume_.set("uWorldToGal", mat3(glm::mat3_cast(glm::inverse(g->orient))));
        double ang = g->radius / std::max(glm::length(v.camPos - g->pos) / units::LY, 1.0);
        volume_.set("uGain", gain * (float)smoothstepd(0.045, 0.06, ang));
        volume_.set("uSteps", volumeSteps);
        // Conservative screen rectangle of the bounding sphere.
        vec4 rect(-1, -1, 1, 1);
        dvec3 c = (g->pos - v.camPos);
        double d = glm::length(c);
        double Rb = g->radius * 1.3 * units::LY;
        if (d > Rb * 1.5) {
            dvec3 right = v.camRot[0], up = v.camRot[1];
            dvec3 nearC = c - (c / d) * Rb;
            vec2 lo(1e9f), hi(-1e9f);
            bool ok = true;
            for (int i = 0; i < 4 && ok; i++) {
                dvec3 p = nearC + right * (Rb * ((i & 1) ? 1.0 : -1.0)) + up * (Rb * ((i & 2) ? 1.0 : -1.0));
                vec2 ndc;
                if (!v.project(p, ndc)) ok = false;
                lo = glm::min(lo, ndc);
                hi = glm::max(hi, ndc);
            }
            if (ok) rect = vec4(glm::max(lo, vec2(-1.0f)), glm::min(hi, vec2(1.0f)));
        }
        if (rect.x >= rect.z || rect.y >= rect.w) continue;
        volume_.set("uRect", rect);
        glBindVertexArray(r.fullscreenVao());
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    if (!volumes.empty()) {
        glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo);
        glViewport(0, 0, v.width, v.height);
        composite_.use();
        composite_.set("uSrc", 0);
        half_.bind(0);
        r.drawFullscreen();
    }
    (void)pxAngle;
    glDisable(GL_BLEND);
}
