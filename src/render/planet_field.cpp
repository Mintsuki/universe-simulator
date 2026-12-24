// The cloud field: the bodies of all clouds around the camera, and the light that reaches every
// place among them, worked out ahead on the GPU in three nested boxes (see
// shaders/planet/cloud_field.glsl), so that the rays through the clouds need not do it over and over.
#include "render/planet_renderer.h"
#include <algorithm>
#include <cmath>

using namespace units;

static constexpr int FIELD_N = 256, FIELD_Z = 64, LIGHT_N = 128, LIGHT_Z = 32;
static constexpr double FIELD_HALF[3] = {15000.0, 56000.0, 165000.0};
static constexpr double WRAP = 688000.0; // where the drift of the patterns wraps

bool PlanetRenderer::updateCloudField(PlanetGpu& pg, const Body& b, const dvec3& camBody, const dvec3& sunB, double simTime) {
    const double R = b.radius + b.atm.cloudHeight, alt = glm::length(camBody) - b.radius;
    if (!pg.macro || !pg.cloudsReady || alt > FIELD_REACH + 20000.0) {
        fieldBody_ = 0;
        return false;
    }
    ensureCloudNoise();
    if (!field_.id) {
        field_.create3D(FIELD_N, FIELD_N, FIELD_Z * 3, GL_RGBA8);
        fieldLight_.create3D(LIGHT_N, LIGHT_N, LIGHT_Z * 3, GL_RG16F);
        for (Texture* t : {&field_, &fieldLight_}) {
            t->filter(GL_LINEAR, GL_LINEAR);
            t->wrap(GL_CLAMP_TO_EDGE);
        }
        fieldColumn_.create2DArray(FIELD_N, FIELD_N, 3, GL_RGBA16F);
        fieldColumn_.filter(GL_LINEAR, GL_LINEAR);
        fieldColumn_.wrap(GL_CLAMP_TO_EDGE);
    }
    const dvec3 n = glm::normalize(camBody);
    // After a single jump in time all is renewed at once (when time runs that fast, bit by bit as ever).
    const double passed = std::abs(simTime - fieldTime_);
    const bool jump = passed > 60.0, leap = fieldBody_ != b.id || passed > 900.0 || (jump && !fieldJumped_) || fieldMap_ != pg.cloudFront + 100.0 * pg.cloudTime;
    fieldJumped_ = jump;
    fieldBody_ = b.id;
    fieldTime_ = simTime;
    fieldMap_ = pg.cloudFront + 100.0 * pg.cloudTime;
    // A box stays where it is (but for the wind) as long as the camera is about its middle.
    bool whole[3] = {false, false, false};
    for (int k = 0; k < 3; k++) {
        FieldBox& B = box_[k];
        dvec3 drift = pg.cloudOffset - B.ref;
        for (int i = 0; i < 3; i++) drift[i] -= WRAP * std::round(drift[i] / WRAP);
        B.shift = dvec2(glm::dot(drift, B.e1), glm::dot(drift, B.e2));
        double off = B.valid ? glm::length(dvec2(glm::dot(n, B.e1), glm::dot(n, B.e2)) * R + B.shift) : 1e30;
        if (leap || !B.valid || off > 0.3 * FIELD_HALF[k] || glm::dot(n, B.n) < 0.5) {
            B.valid = true;
            B.n = n;
            B.e1 = glm::normalize(glm::cross(std::abs(n.z) < 0.95 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), n));
            B.e2 = glm::cross(n, B.e1);
            B.ref = pg.cloudOffset;
            B.shift = dvec2(0.0);
            whole[k] = true;
        }
    }
    auto fill = [&](int k, int from, int to) {
        cloudGrid_.use();
        setAtmoUniforms(cloudGrid_, b);
        setWeatherUniforms(cloudGrid_, pg, 6, 3, simTime);
        setStormUniforms(cloudGrid_, b.id, 2);
        setOroUniforms(cloudGrid_, b.id, 1);
        cloudGrid_.set("uCloudNoise", 4);
        cloudNoise_.bind(4);
        cloudGrid_.set("uElevCube", 10);
        pg.elevCube.bind(10);
        cloudGrid_.set("uCloudR", (float)R);
        cloudGrid_.set("uCloudThick", b.atm.cloudThickness);
        cloudGrid_.set("uWeatherTexelM", (float)(b.radius * PI * 0.5 / 1024.0));
        cloudGrid_.set("uCloudOffset", vec3(pg.cloudOffset));
        vec3 evo[4];
        for (int i = 0; i < 4; i++) evo[i] = vec3(pg.evo[i]);
        cloudGrid_.setArr("uEvo", evo, 4);
        setBoxes(cloudGrid_);
        cloudGrid_.set("uBox", k);
        cloudGrid_.set("uSlices", ivec2(from, to));
        glBindImageTexture(0, field_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA8);
        glBindImageTexture(1, fieldColumn_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        glDispatchCompute(FIELD_N / 8, FIELD_N / 8, 1);
        glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    };
    auto light = [&](int k, int from, int to) {
        cloudLight_.use();
        cloudLight_.set("uCloudR", (float)R);
        cloudLight_.set("uCloudThick", b.atm.cloudThickness);
        cloudLight_.set("uDensity", CLOUD_DENSITY);
        cloudLight_.set("uSunB", vec3(sunB));
        setBoxes(cloudLight_);
        cloudLight_.set("uField", 4);
        field_.bind(4);
        cloudLight_.set("uFieldColumn", 6);
        fieldColumn_.bind(6);
        cloudLight_.set("uBox", k);
        cloudLight_.set("uSlices", ivec2(from, to));
        glBindImageTexture(0, fieldLight_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RG16F);
        glDispatchCompute(LIGHT_N / 8, LIGHT_N / 8, (to - from + 3) / 4);
        glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    };
    bool any = false;
    for (int k = 2; k >= 0; k--)
        if (whole[k]) fill(k, 0, FIELD_Z), box_[k].step = 0, any = true;
    for (int k = 2; k >= 0; k--)
        if (whole[k]) light(k, 0, LIGHT_Z);
    if (any) return true;
    // Otherwise a piece of one box a frame: eight pieces of clouds, then two of light. The inner
    // boxes come round more often.
    // (More of it when time runs fast, or the pieces would show the clouds of different times.)
    static const int turn[4] = {0, 1, 0, 2};
    for (int n = std::clamp((int)std::ceil(passed / 1.5), 1, 5); n > 0; n--) {
        int k = turn[fieldTurn_++ & 3];
        FieldBox& B = box_[k];
        if (B.step < 8) fill(k, B.step * FIELD_Z / 8, (B.step + 1) * FIELD_Z / 8);
        else light(k, (B.step - 8) * LIGHT_Z / 2, (B.step - 7) * LIGHT_Z / 2);
        B.step = (B.step + 1) % 10;
    }
    return true;
}

void PlanetRenderer::setBoxes(Shader& s) {
    vec3 n[3], e1[3], e2[3];
    vec2 shift[3];
    for (int k = 0; k < 3; k++) n[k] = vec3(box_[k].n), e1[k] = vec3(box_[k].e1), e2[k] = vec3(box_[k].e2), shift[k] = vec2(box_[k].shift);
    s.setArr("uFieldN", n, 3);
    s.setArr("uFieldE1", e1, 3);
    s.setArr("uFieldE2", e2, 3);
    glUniform2fv(s.loc("uFieldShift"), 3, &shift[0].x);
    s.set("uFieldHalf", vec3((float)FIELD_HALF[0], (float)FIELD_HALF[1], (float)FIELD_HALF[2]));
}

void PlanetRenderer::setFieldUniforms(Shader& s, uint64_t body, int unit, int unitColumn, int unitLight) {
    const bool on = fieldBody_ != 0 && fieldBody_ == body;
    s.set("uFieldOn", on ? 1 : 0);
    s.set("uField", unit);
    s.set("uFieldColumn", unitColumn);
    s.set("uFieldLight", unitLight);
    if (!on) return;
    field_.bind(unit);
    fieldColumn_.bind(unitColumn);
    fieldLight_.bind(unitLight);
    setBoxes(s);
}

void PlanetRenderer::updateHighMap(PlanetGpu& pg, const Body& b, const dvec3& camBody, const dvec3& sunB, double simTime, const HighNow& now, const Texture& noise) {
    ensureCloudNoise();
    if (!highMap_.id) {
        highMap_.create2DArray(HIGH_N, HIGH_N, 4, GL_RGBA16F);
        highMap_.filter(GL_LINEAR, GL_LINEAR);
        highMap_.wrap(GL_CLAMP_TO_EDGE);
    }
    const double R = now.R.x;
    const dvec3 n = glm::normalize(camBody);
    const double kept = pg.cloudFront + 100.0 * pg.cloudTime;
    FieldBox& B = highBox_;
    dvec3 drift = pg.cloudOffset - B.ref;
    for (int i = 0; i < 3; i++) drift[i] -= WRAP * std::round(drift[i] / WRAP);
    B.shift = dvec2(glm::dot(drift, B.e1), glm::dot(drift, B.e2));
    const double off = B.valid ? glm::length(dvec2(glm::dot(n, B.e1), glm::dot(n, B.e2)) * R + B.shift) : 1e30;
    // (A layer that comes near was left out so far.)
    const bool came = (now.near.x > 0.0f && highWas_.x <= 0.0f) || (now.near.y > 0.0f && highWas_.y <= 0.0f);
    const bool whole = highBody_ != b.id || std::abs(simTime - highTime_) > 900.0 || highKept_ != kept || came || !B.valid || off > HIGH_HALF - 24500.0 || glm::dot(n, B.n) < 0.5;
    highBody_ = b.id;
    highTime_ = simTime;
    highKept_ = kept;
    highWas_ = now.near;
    if (whole) {
        B.valid = true;
        B.n = n;
        B.e1 = glm::normalize(glm::cross(std::abs(n.z) < 0.95 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), n));
        B.e2 = glm::cross(n, B.e1);
        B.ref = pg.cloudOffset;
        B.shift = dvec2(0.0);
        B.step = 0;
    }
    const int PIECES = 16, from = whole ? 0 : B.step * HIGH_N / PIECES, to = whole ? HIGH_N : (B.step + 1) * HIGH_N / PIECES;
    if (!whole) B.step = (B.step + 1) % PIECES;
    Shader& s = highGrid_;
    s.use();
    setAtmoUniforms(s, b);
    setStormUniforms(s, b.id, 2);
    setOroUniforms(s, b.id, 1);
    s.set("uCloudNoise", 4);
    cloudNoise_.bind(4);
    s.set("uNoise3D", 5);
    noise.bind(5);
    s.set("uHigh", 13);
    pg.high[pg.cloudFront].bind(13);
    setNextMap(s, "uHighNext", pg, true, 12, simTime);
    s.set("uHasHigh", 1);
    s.set("uHighR", now.R);
    s.set("uHighNear", now.near);
    s.set("uWindStrong", now.windStrong);
    s.set("uHighDrift", vec3(pg.cloudOffset));
    s.set("uSunB", vec3(sunB));
    s.set("uSize", HIGH_N);
    s.set("uRows", ivec2(from, to));
    setHighMap(s, -1);
    glBindImageTexture(0, highMap_.id, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    glDispatchCompute(HIGH_N / 8, (to - from + 7) / 8, 1);
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void PlanetRenderer::setHighMap(Shader& s, int unit) {
    s.set("uHighN", vec3(highBox_.n));
    s.set("uHighE1", vec3(highBox_.e1));
    s.set("uHighE2", vec3(highBox_.e2));
    s.set("uHighHalf", (float)HIGH_HALF);
    s.set("uHighShift", vec2(highBox_.shift));
    if (unit < 0) return;
    s.set("uHighMap", unit);
    if (highMap_.id) highMap_.bind(unit);
}
