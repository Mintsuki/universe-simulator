// What the small bodies of a system look like from afar: belts of asteroids as swarms of
// dots, and comets with their coma, jets, dust tail and ion tail.
#pragma once

#include "render/renderer.h"
#include "world/world.h"
#include "system/system.h"
#include <vector>

class SystemRenderer;

class SmallRenderer {
public:
    bool init();
    void reload();
    // Dots on the orbits of the belts, a map drawn into the sky more than a view. alpha 0..1.
    void renderBelts(Renderer& r, const FrameView& v, World& w, float alpha);
    // Additive, into the scene. starGain: how well faint things show (as for the stars).
    void renderComets(Renderer& r, const FrameView& v, World& w, SystemRenderer& sys, float starGain);
    bool showBelts = true;

private:
    struct Swarm {
        uint32_t seed = 0;
        GLuint vao = 0, vbo = 0;
        int count = 0;
        double base = 0; // the time its positions are counted from
    };
    std::vector<Swarm> swarms_;
    void fill(Swarm& s, const Belt& b, double t);
    // Soft round blobs of dust (camera-relative position, size, how much sunlight they scatter).
    struct Puff { vec3 pos; float sigma; float area; float kind; };
    struct Strand { vec3 pos; vec3 along; float across, half, bright, pad; };
    Shader belt_, puff_, strand_, coma_, show_;
    GLuint puffVao_ = 0, puffVbo_ = 0, strandVao_ = 0, strandVbo_ = 0;
    Texture light_;
    Framebuffer lightFbo_;
    int lightW_ = 0, lightH_ = 0;
    double lastTime_ = 0;
};
