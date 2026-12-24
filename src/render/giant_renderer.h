// The sky of gas and ice giants close by: clouds one flies among, thunderstorms, lightning, and no ground
// (shaders/giant). From farther off the globe drawn by SystemRenderer takes over.
#pragma once

#include "render/renderer.h"
#include "system/giant_weather.h"
#include "system/system.h"

class PlanetRenderer;

class GiantRenderer {
public:
    bool init();
    void reload();
    void render(Renderer& r, const FrameView& v, const StarSystem& sys, int index, double simTime, PlanetRenderer& planets, float fade);
    // What a shader that includes giant/clouds.glsl needs to know (noise on unit 5).
    static void setClouds(Renderer& r, Shader& s, const Body& b, double simTime, double sunZ);

private:
    static constexpr int LEVELS = 3, MAP_N = 512, PIECES = 16;
    struct Square {
        bool valid = false;
        dvec3 n{0, 0, 1}, e1{1, 0, 0}, e2{0, 1, 0};
        int step = 0;
    };
    struct Flash { dvec3 at; double start, dur; float strength; }; // body frame (m), wall clock (s)
    Shader map_, sky_, resolve_, show_;
    Texture mapA_, mapB_, rawCol_, rawDist_, rawGlow_, col_[2], info_[2];
    Framebuffer rawFbo_, fbo_[2];
    Square squares_[LEVELS];
    uint64_t body_ = 0;
    int w_ = 0, h_ = 0, cur_ = 0, turn_ = 0, leaps_ = 0;
    uint32_t frame_ = 0;
    double time_ = 0, wall_ = 0, passed_ = 0;
    dvec3 pattern_{0.0}, evo_[3]{};
    std::vector<giants::Cell> cells_;
    std::vector<Flash> flashes_;
    uint64_t dice_ = 0x91A47;
    struct { uint64_t body = 0; uint32_t frame = 0; mat4 viewProj{1.0f}; dmat3 bodyRot{1.0}; dvec3 centerRel{0.0}; } prev_;
    void targets(int w, int h);
    void updateMaps(Renderer& r, const Body& b, const dvec3& camB, const dvec3& sunB, double simTime, double passed, bool leap);
    void updateLightning(const Body& b, const dvec3& camB, double now);
    void setMaps(Shader& s, double half);
};
