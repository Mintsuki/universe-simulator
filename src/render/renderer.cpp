#include "render/renderer.h"
#include "core/log.h"
#include "core/jobs.h"
#include "core/noise.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>

struct FrameUBOData {
    mat4 proj, view, viewProj, invViewProj;
    vec4 viewport, camInfo, exposureTime;
};

bool FrameView::project(const dvec3& rel, vec2& ndc) const {
    dvec3 v = glm::transpose(camRot) * rel;
    if (v.z >= 0) return false;
    double f = 1.0 / std::tan(fovY * 0.5);
    double aspect = (double)width / height;
    ndc = vec2((float)(v.x * f / aspect / -v.z), (float)(v.y * f / -v.z));
    return true;
}

bool Renderer::init() {
    glGenBuffers(1, &ubo_);
    glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(FrameUBOData), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubo_);
    vao_ = makeFullscreenVAO();
    bool ok = true;
    ok &= downsample_.loadGraphics("post/fullscreen.vert", "post/downsample.frag");
    ok &= upsample_.loadGraphics("post/fullscreen.vert", "post/upsample.frag");
    ok &= luminance_.loadGraphics("post/fullscreen.vert", "post/luminance.frag");
    ok &= tonemap_.loadGraphics("post/fullscreen.vert", "post/tonemap.frag");
    ok &= fxaa_.loadGraphics("post/fullscreen.vert", "post/fxaa.frag");
    glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    glEnable(GL_PROGRAM_POINT_SIZE);
    buildNoise3D();

    lumTex_.create2D(64, 64, GL_R32F);
    lumTex_.filter(GL_NEAREST, GL_NEAREST);
    lumFbo_.create();
    lumFbo_.attach(GL_COLOR_ATTACHMENT0, lumTex_);
    glGenBuffers(3, lumPbo_);
    for (int i = 0; i < 3; i++) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, lumPbo_[i]);
        glBufferData(GL_PIXEL_PACK_BUFFER, 64 * 64 * 4, nullptr, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    return ok;
}

void Renderer::reloadShaders() {
    downsample_.reload();
    upsample_.reload();
    luminance_.reload();
    tonemap_.reload();
    fxaa_.reload();
}

void Renderer::buildNoise3D() {
    const int N = 128, CELLS = 16;
    std::vector<uint8_t> data((size_t)N * N * N * 4);
    // Tileable gradient noise: lattice hashed modulo the period.
    auto tileNoise = [&](dvec3 p, uint32_t seed) {
        dvec3 fl = glm::floor(p);
        dvec3 f = p - fl;
        dvec3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
        double n[8];
        for (int i = 0; i < 8; i++) {
            int dx = i & 1, dy = (i >> 1) & 1, dz = (i >> 2) & 1;
            int x = ((int)fl.x + dx) & (CELLS - 1), y = ((int)fl.y + dy) & (CELLS - 1), z = ((int)fl.z + dz) & (CELLS - 1);
            n[i] = glm::dot(cnoise::grad(cnoise::hash3(x, y, z, seed)), f - dvec3(dx, dy, dz));
        }
        double x00 = lerpd(n[0], n[1], u.x), x10 = lerpd(n[2], n[3], u.x);
        double x01 = lerpd(n[4], n[5], u.x), x11 = lerpd(n[6], n[7], u.x);
        return lerpd(lerpd(x00, x10, u.y), lerpd(x01, x11, u.y), u.z) * 1.1;
    };
    JobSystem::get().parallelFor(N, [&](int z) {
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                dvec3 p = dvec3(x, y, z) * ((double)CELLS / N);
                size_t idx = (((size_t)z * N + y) * N + x) * 4;
                for (int c = 0; c < 4; c++) {
                    double v = tileNoise(p, 1000u + (uint32_t)c * 7919u);
                    data[idx + c] = (uint8_t)std::clamp((int)std::lround((v * 0.5 + 0.5) * 255.0), 0, 255);
                }
            }
    });
    noise3D_.create3D(N, N, N, GL_RGBA8);
    glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, N, N, N, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
    noise3DMip_.create3D(N, N, N, GL_RGBA8, 8);
    glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, N, N, N, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
    glGenerateMipmap(GL_TEXTURE_3D);
}

const Texture& Renderer::slope3D() {
    if (slope3D_.id) return slope3D_;
    const int N = 192, CELLS = 16;
    std::vector<uint8_t> data((size_t)N * N * N * 4, 255);
    JobSystem::get().parallelFor(N, [&](int z) {
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                const dvec3 p = (dvec3(x, y, z) + 0.5) * ((double)CELLS / N), fl = glm::floor(p), f = p - fl;
                const dvec3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
                dvec3 slope(0.0);
                for (int i = 0; i < 8; i++) {
                    const ivec3 d(i & 1, (i >> 1) & 1, (i >> 2) & 1), c = (ivec3(fl) + d) & (CELLS - 1);
                    const dvec3 g = cnoise::grad(cnoise::hash3(c.x, c.y, c.z, 1000u)), w = glm::mix(1.0 - u, u, dvec3(d)), dw = du * (dvec3(d) * 2.0 - 1.0);
                    const double v = glm::dot(g, f - dvec3(d));
                    slope += g * (w.x * w.y * w.z) + v * dvec3(dw.x * w.y * w.z, w.x * dw.y * w.z, w.x * w.y * dw.z);
                }
                uint8_t* o = &data[(((size_t)z * N + y) * N + x) * 4];
                for (int k = 0; k < 3; k++) o[k] = (uint8_t)std::clamp((int)std::lround((slope[k] * 1.1 / 6.0 + 0.5) * 255.0), 0, 255);
            }
    });
    slope3D_.create3D(N, N, N, GL_RGBA8, 6);
    glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, N, N, N, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
    glGenerateMipmap(GL_TEXTURE_3D);
    return slope3D_;
}

void Renderer::resize(int w, int h) {
    if (w == w_ && h == h_) return;
    w_ = w;
    h_ = h;
    hdrColor_.create2D(w, h, GL_RGBA16F);
    hdrDepth_.create2D(w, h, GL_DEPTH_COMPONENT32F);
    hdrDepth_.filter(GL_NEAREST, GL_NEAREST);
    depthCopy_.create2D(w, h, GL_DEPTH_COMPONENT32F);
    depthCopy_.filter(GL_NEAREST, GL_NEAREST);
    hdrFbo_.create();
    hdrFbo_.attach(GL_COLOR_ATTACHMENT0, hdrColor_);
    hdrFbo_.attach(GL_DEPTH_ATTACHMENT, hdrDepth_);
    hdrFbo_.complete();
    colorFbo_.create();
    colorFbo_.attach(GL_COLOR_ATTACHMENT0, hdrColor_);
    colorFbo_.complete();
    depthCopyFbo_.create();
    depthCopyFbo_.attach(GL_DEPTH_ATTACHMENT, depthCopy_);
    glDrawBuffer(GL_NONE);
    depthCopyFbo_.complete();

    ldr_.create2D(w, h, GL_RGBA8);
    ldrFbo_.create();
    ldrFbo_.attach(GL_COLOR_ATTACHMENT0, ldr_);
    ldrFbo_.complete();

    bloom_.clear();
    bloomFbo_.clear();
    int bw = w / 2, bh = h / 2;
    for (int i = 0; i < 7 && bw >= 4 && bh >= 4; i++) {
        bloom_.emplace_back();
        bloom_.back().create2D(bw, bh, GL_R11F_G11F_B10F);
        bloomFbo_.emplace_back();
        bloomFbo_.back().create();
        bloomFbo_.back().attach(GL_COLOR_ATTACHMENT0, bloom_.back());
        bw /= 2;
        bh /= 2;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::bindSceneFbo() const {
    glBindFramebuffer(GL_FRAMEBUFFER, hdrFbo_.id);
    glViewport(0, 0, w_, h_);
}

void Renderer::bindColorOnlyFbo() const {
    glBindFramebuffer(GL_FRAMEBUFFER, colorFbo_.id);
    glViewport(0, 0, w_, h_);
}

void Renderer::drawFullscreen() const {
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

void Renderer::snapshotDepth() {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, hdrFbo_.id);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, depthCopyFbo_.id);
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, hdrFbo_.id);
}

void Renderer::beginScene(FrameView& v) {
    resize(v.width, v.height);
    dt_ = std::clamp(v.time - lastTime_, 0.0, 0.25);
    lastTime_ = v.time;
    updateExposureFromReadback();

    setView(v, exposure_);
    bindSceneFbo();
    glDepthMask(GL_TRUE);
    glClearColor(0, 0, 0, 0);
    glClearDepth(0.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDepthFunc(GL_GREATER);
}

void Renderer::setView(FrameView& v, float exposureValue) {
    double aspect = (double)v.width / v.height;
    double f = 1.0 / std::tan(v.fovY * 0.5);
    mat4 P(0.0f);
    P[0][0] = (float)(f / aspect);
    P[1][1] = (float)f;
    P[2][3] = -1.0f;
    P[3][2] = (float)v.nearPlane;
    dmat3 viewRot = glm::transpose(v.camRot);
    mat4 V = mat4(mat3(viewRot));
    v.proj = P;
    v.view = V;
    v.viewProj = P * V;
    // Invert in double for accuracy, then convert.
    dmat4 Pd(0.0);
    Pd[0][0] = f / aspect;
    Pd[1][1] = f;
    Pd[2][3] = -1.0;
    Pd[3][2] = v.nearPlane;
    v.invViewProj = mat4(glm::inverse(Pd * dmat4(viewRot)));
    double pxAngle = 2.0 * std::tan(v.fovY * 0.5) / v.height;
    v.pixelSolidAngle = (float)(pxAngle * pxAngle);

    FrameUBOData d;
    d.proj = v.proj;
    d.view = v.view;
    d.viewProj = v.viewProj;
    d.invViewProj = v.invViewProj;
    d.viewport = vec4((float)v.width, (float)v.height, 1.0f / v.width, 1.0f / v.height);
    d.camInfo = vec4((float)v.nearPlane, (float)std::tan(v.fovY * 0.5), (float)aspect, v.pixelSolidAngle);
    d.exposureTime = vec4(exposureValue, (float)std::fmod(v.time, 3600.0), starGain, (float)(v.frame % 1024));
    glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof d, &d);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubo_);
}

void Renderer::updateExposureFromReadback() {
    // Read the luminance written two frames ago.
    float used = exposure_;
    if (lumFrame_ >= 3) {
        int slot = (int)((lumFrame_ + 1) % 3);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, lumPbo_[slot]);
        const float* p = (const float*)glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 64 * 64 * 4, GL_MAP_READ_BIT);
        if (p) {
            static std::vector<float> v(64 * 64);
            memcpy(v.data(), p, 64 * 64 * 4);
            if (getenv("EXPO_DEBUG") && (lumFrame_ % 30) == 0) {
                LOGI("lum samples: %g %g %g %g %g", v[0], v[1000], v[2080], v[3000], v[4095]);
                float px[4];
                glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, hdrFbo_.id);
                glReadPixels(w_ / 2, h_ / 2, 1, 1, GL_RGBA, GL_FLOAT, px);
                LOGI("hdr center (prev frame): %g %g %g", px[0], px[1], px[2]);
                glBindBuffer(GL_PIXEL_PACK_BUFFER, lumPbo_[slot]);
            }
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            // Values are pre-exposed with roughly the current exposure.
            // Meter on the brighter part of the frame (an object against black space
            // should be exposed for itself), with a cap so highlights do not clip.
            std::sort(v.begin(), v.end());
            size_t nv = v.size();
            double logSum = 0;
            int n = 0;
            // In sunlight, count only what is lit: black sky around a small body
            // would otherwise overexpose it.
            size_t first = nv * 65 / 100;
            if (incidentIrradiance > 0) {
                float lit = v[(size_t)(nv * 0.985)] * 0.04f;
                size_t i0 = std::lower_bound(v.begin(), v.end(), lit) - v.begin();
                first = std::max(first, std::min(i0, nv * 97 / 100));
            }
            for (size_t i = first; i < nv; i++) {
                logSum += std::log(std::max((double)v[i], 1e-5) / used);
                n++;
            }
            double p98 = v[(size_t)(nv * 0.985)] / used;
            double logAvg = std::exp(logSum / std::max(n, 1));
            double meas = std::max({logAvg, p98 * 0.25, 1e-30});
            // Dark scenes (night sky, deep space) keep a low key so they stay dark.
            double brightness = std::clamp((std::log10(std::max(logAvg, 1e-9)) - 1.5) / 3.0, 0.0, 1.0);
            double key = 0.035 + (0.18 - 0.035) * brightness;
            double target = key / meas;
            // Incident-light metering for sunlit scenes: keeps dark worlds dark and
            // bright ones bright instead of normalising everything to grey.
            if (incidentIrradiance > 0) {
                double inc = whiteLevel * 3.14159265 / incidentIrradiance;
                double w = 0.78 * smoothstepd(0.01, 0.12, p98 * inc);
                target = std::exp(std::log(target) * (1.0 - w) + std::log(inc) * w);
            }
            // Near a star, adapt no further than a moonlit night (~1000x daylight
            // exposure): night sides stay dark and lightning or city-like specks of
            // light stay specks instead of blowing out the frame.
            if (incidentIrradiance > 0) target = std::min(target, 1.2 * 3.14159265 / incidentIrradiance * 1000.0);
            if (subjectWeight > 0) target = std::min(target, std::exp(std::log(target) * (1.0 - subjectWeight) + std::log(subjectExposure) * subjectWeight));
            target *= std::pow(2.0, (double)evBias);
            if (getenv("EXPO_DEBUG") && (lumFrame_ % 30) == 0)
                LOGI("exposure %.3g: logAvg %.3g p98 %.3g max %.3g target %.3g", exposure_, logAvg, p98, v.back() / used, target);
            target = std::clamp(target, 1e-20, 0.6); // (an accretion disk outshines the Sun's surface thousands of times)
            if (autoExposure) {
                double gap = std::abs(std::log(target) - std::log(exposure_));
                double k = 1.0 - std::exp(-dt_ * (1.5 + 1.2 * gap));
                double le = std::log(exposure_) + (std::log(target) - std::log(exposure_)) * k;
                exposure_ = (float)std::exp(le);
            }
        } else {
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }
    if (!autoExposure) exposure_ = manualExposure;
    exposure_ = std::max(exposure_, 1e-24f);
}

void Renderer::endScene() {
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glBindVertexArray(vao_);

    // Bloom chain.
    downsample_.use();
    downsample_.set("uSrc", 0);
    const Texture* src = &hdrColor_;
    for (size_t i = 0; i < bloom_.size(); i++) {
        bloomFbo_[i].bind();
        glViewport(0, 0, bloom_[i].w, bloom_[i].h);
        src->bind(0);
        downsample_.set("uSrcTexel", vec2(1.0f / src->w, 1.0f / src->h));
        downsample_.set("uFirst", i == 0 ? 1 : 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        src = &bloom_[i];
    }
    // Luminance for auto exposure from a small bloom level.
    {
        size_t li = std::min<size_t>(3, bloom_.size() - 1);
        lumFbo_.bind();
        glViewport(0, 0, 64, 64);
        luminance_.use();
        luminance_.set("uSrc", 0);
        bloom_[li].bind(0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, lumPbo_[lumFrame_ % 3]);
        glReadPixels(0, 0, 64, 64, GL_RED, GL_FLOAT, nullptr);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        lumFrame_++;
    }
    upsample_.use();
    upsample_.set("uSrc", 0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int i = (int)bloom_.size() - 1; i > 0; i--) {
        bloomFbo_[i - 1].bind();
        glViewport(0, 0, bloom_[i - 1].w, bloom_[i - 1].h);
        bloom_[i].bind(0);
        upsample_.set("uSrcTexel", vec2(1.0f / bloom_[i].w, 1.0f / bloom_[i].h));
        upsample_.set("uRadius", 1.0f);
        upsample_.set("uWeight", 1.0f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glDisable(GL_BLEND);

    ldrFbo_.bind();
    glViewport(0, 0, w_, h_);
    tonemap_.use();
    tonemap_.set("uWhiteBalance", whiteBalance);
    tonemap_.set("uScene", 0);
    tonemap_.set("uBloom", 1);
    tonemap_.set("uBloomStrength", bloomStrength);
    tonemap_.set("uSaturation", saturation);
    hdrColor_.bind(0);
    bloom_[0].bind(1);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w_, h_);
    fxaa_.use();
    fxaa_.set("uSrc", 0);
    fxaa_.set("uDepth", 1);
    fxaa_.set("uSharpen", sharpen);
    ldr_.bind(0);
    hdrDepth_.bind(1);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glActiveTexture(GL_TEXTURE0);
}
