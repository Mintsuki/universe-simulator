#pragma once

#include "render/renderer.h"
#include "universe/universe.h"
#include <unordered_map>
#include <memory>

class GalaxyRenderer {
public:
    bool init(Renderer& r);
    void reload();
    // host: galaxy the camera is inside (nullptr in intergalactic space).
    void render(Renderer& r, const FrameView& v, Universe& u, const Galaxy* host);
    float gain = 1.0f;
    int volumeSteps = 96;
    float emitStartLy = 250.0f; // individual stars are drawn closer than this

private:
    Shader cube_, sky_, volume_, sprite_, composite_, bake_;
    struct Baked {
        Texture vol;
        vec3 extent{1.0f};
        uint32_t lastUsed = 0;
    };
    std::unordered_map<uint64_t, std::unique_ptr<Baked>> baked_;
    uint32_t frameNo_ = 0;
    Baked& bakedFor(Renderer& r, const Galaxy& g);
    Texture half_;
    Framebuffer halfFbo_;
    Texture cubes_[2];
    Framebuffer cubeFbo_;
    int cubeSize_ = 512;
    int front_ = 0;      // cubemap being displayed
    int nextFace_ = 6;   // face of the back cubemap to render next (6 = idle)
    bool haveFront_ = false;
    uint64_t cubeGalaxy_ = 0, backGalaxy_ = 0;
    dvec3 cubeCamLy{1e30}, backCamLy{1e30};
    dmat3 backWorldToGal{1.0};

    GLuint spriteVao_ = 0, spriteVbo_ = 0;
    int spriteCount_ = 0;
    BigPos spriteAnchor_;
    std::vector<const Galaxy*> spriteSrc_;
    const void* lastNearbyPtr_ = nullptr;
    size_t lastNearbySize_ = 0;

    void setGalaxyUniforms(Shader& s, const Galaxy& g);
    void renderCubeFace(Renderer& r, const Galaxy& g, int face);
};
