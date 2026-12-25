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
    // Goes on with the flow map of a giant that is so many pixels wide. (Before it is drawn.)
    void updateFlow(Renderer& r, const Body& b, double simTime, double pixels);
    // What a shader that includes giant/clouds.glsl needs to know (noise on units 5 and 6), as seen from a
    // direction n (body frame) and an altitude ...
    void setClouds(Renderer& r, Shader& s, const Body& b, double simTime, double sunZ, const dvec3& n, double altitude);
    // ... and one that includes giant/sky.glsl: the gas above them, the sun (body frame), the rings.
    static void setAir(Shader& s, const Body& b, const dvec3& up, const dvec3& sun, const dvec3& sunB, float shine);

private:
    static constexpr int LEVELS = 4, MAP_N = 768, PIECES = 32;
    // Each level has two squares: the one in use, and the next being made piece by piece.
    struct Square { dvec3 n{0, 0, 1}, e1{1, 0, 0}, e2{0, 1, 0}; };
    struct Level {
        Square at[2];
        int now = 0;
        bool valid = false, stale = false; // stale: from before a leap in time
    };
    struct Flash { dvec3 at; double start, dur; float strength; }; // body frame (m), wall clock (s)
    Shader map_, sky_, resolve_, show_, flowMake_;
    // Where the air has come from (giant/flow.comp), for the giants last seen.
    static constexpr int FLOW_N = 512, FLOW_ROWS = 64;
    struct Flow { uint64_t body = 0; uint64_t used = 0; Texture map[2]; int step = 0; bool ready = false; } flow_[3];
    uint64_t flowClock_ = 0;
    Texture mapA_, mapB_, rawCol_, rawDist_, rawGlow_, col_[2], info_[2];
    Framebuffer rawFbo_, fbo_[2];
    Level levels_[LEVELS];
    bool mapFlow_ = false; // they were made with the flow map
    int making_ = -1, step_ = 0; // the level whose next square is being made, and how far
    struct { uint64_t body = 0; double time = -1.0; dvec3 n{0.0}; std::vector<giants::Cell> all; } seen_; // the storms about a place
    uint64_t body_ = 0;
    int w_ = 0, h_ = 0, cur_ = 0, turn_ = 0;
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
    void setMaps(Shader& s, double cell);
    void setLook(Shader& s, const Body& b, double simTime); // of the bands
    const std::vector<giants::Cell>& cellsAt(const Body& b, double simTime, const dvec3& n);
};
