#pragma once

#include "render/renderer.h"
#include "universe/stars.h"

class StarfieldRenderer {
public:
    bool init();
    void reload() { shader_.reload(); }
    void render(Renderer& r, const FrameView& v, StarField& field, float starGain, double cullNearLy);
    size_t drawn() const { return count_; }

private:
    Shader shader_;
    GLuint vao_ = 0, vbo_ = 0;
    size_t count_ = 0;
    dvec3 anchorLy{0};
    uint64_t galaxyId_ = 0;
    void rebuild(StarField& field, const dvec3& anchor);
};
