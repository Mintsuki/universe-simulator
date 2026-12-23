// Comets as seen from afar, with their coma, jets, dust tail and ion tail.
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
    // Additive, into the scene. starGain: how well faint things show (as for the stars).
    void renderComets(Renderer& r, const FrameView& v, World& w, SystemRenderer& sys, float starGain);

private:
    // Soft round blobs of dust (camera-relative position, size, how much sunlight they scatter).
    struct Puff { vec3 pos; float sigma; float area; float kind; };
    struct Strand { vec3 pos; vec3 along; float across, half, bright, pad; };
    Shader puff_, strand_, coma_, show_;
    GLuint puffVao_ = 0, puffVbo_ = 0, strandVao_ = 0, strandVbo_ = 0;
    Texture light_;
    Framebuffer lightFbo_;
    int lightW_ = 0, lightH_ = 0;
    double lastTime_ = 0;
};
