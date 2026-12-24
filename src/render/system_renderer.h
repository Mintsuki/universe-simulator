// Draws the active star system: bodies as points when tiny, as spheres or
// LOD terrain when resolved, plus orbits, rings and atmospheres.
#pragma once

#include "render/renderer.h"
#include "world/world.h"
#include <memory>

class PlanetRenderer;
class SmallRenderer;
class CompactRenderer;
class GiantRenderer;
class GalaxyRenderer;

struct BodyScreenInfo {
    int index;
    vec2 ndc;
    float pixelRadius;
    double distance;
    bool visible;
    float shows;  // of a small body too far to be more than a point: its brightness (1: white)
};

class SystemRenderer {
public:
    SystemRenderer();
    ~SystemRenderer();
    bool init(Renderer& r);
    void reload();
    // Opaque bodies, points, orbit lines. Call after the background.
    void render(Renderer& r, const FrameView& v, World& w, int selectedBody, GalaxyRenderer& gal, float starGain);
    // Atmospheres and other screen-space passes that need the depth buffer.
    void renderPost(Renderer& r, const FrameView& v, World& w);

    bool showOrbits = false; // (the system view has them)
    float orbitAlpha = 0.5f;
    const std::vector<BodyScreenInfo>& screenInfo() const { return screen_; }
    PlanetRenderer* planets() { return planets_.get(); }
    CompactRenderer* compact() { return compact_.get(); }
    SmallRenderer* small() { return small_.get(); }
    // Surface height (m above datum) under a planet-frame direction; 0 if unknown.
    double surfaceHeight(World& w, int body, const dvec3& dirBody);

private:
    Shader point_, orbit_, star_, giant_, rocky_, glare_, ring_;
    GLuint ringVao_ = 0, ringVbo_ = 0;
    int ringVerts_ = 0;
    GLuint pointVao_ = 0, pointVbo_ = 0;
    GLuint orbitVao_ = 0, orbitVbo_ = 0;
    GLuint sphereVao_ = 0, sphereVbo_ = 0, sphereIbo_ = 0;
    int sphereIndexCount_ = 0;
    std::vector<BodyScreenInfo> screen_;
    std::unique_ptr<PlanetRenderer> planets_;
    std::unique_ptr<CompactRenderer> compact_;
    std::unique_ptr<SmallRenderer> small_;
    std::unique_ptr<GiantRenderer> sky_;
    void buildSphere();
    // The rings in front of (or behind) the air of their planet.
    void drawRings(Renderer& r, const FrameView& v, const StarSystem& sys, bool front);
};

// Unit conversion: irradiance in W/m^2 to scene radiance units (L_sun / ly^2).
constexpr double W_TO_SCENE = units::LY * units::LY / units::L_SUN;
