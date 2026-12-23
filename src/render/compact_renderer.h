// Black holes and neutron stars: ray traced through curved space, with the
// lensed sky of galaxies, stars and the rest of the system behind them.
#pragma once

#include "render/renderer.h"
#include "render/galaxy_renderer.h"
#include "world/world.h"

class CompactRenderer {
public:
    bool init();
    void reload() { shader_.reload(); }
    // Chooses the compact object to draw this frame (call before the system is
    // drawn), and prepares its sky. Returns its body index or -1.
    int prepare(Renderer& r, const FrameView& v, World& w, GalaxyRenderer& gal);
    // Draws it, after the opaque bodies.
    void render(Renderer& r, const FrameView& v, World& w, float starGain);
    int index() const { return index_; }
    // Is a body behind the object, so that it appears lensed (drawn here)?
    bool behind(const World& w, const FrameView& v, int body) const;
    float diskGain = 1.0f;

private:
    Shader shader_;
    int index_ = -1;
    uint64_t skyBody_ = 0, starsBody_ = 0;
    Texture sky_;
    Framebuffer skyFbo_;
    int skyFace_ = 6;
    static constexpr float SKY_EXPOSURE = 0.3f;
    static constexpr int BINS = 48;
    GLuint binSsbo_ = 0, starSsbo_ = 0;
    size_t starSig_ = 0;
    uint32_t starFrame_ = 0;
    uint64_t lutBody_ = 0;
    double lutMdot_ = -1, lutMass_ = -1;
    Texture lut_;
    double lastSim_ = 0;
    void buildStars(World& w, const BigPos& at, uint64_t self);
    void captureSky(Renderer& r, const FrameView& v, World& w, GalaxyRenderer& gal, const BigPos& at, int faces);
};
