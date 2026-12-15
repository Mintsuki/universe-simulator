#include "render/starfield_renderer.h"

bool StarfieldRenderer::init() {
    bool ok = shader_.loadGraphics("stars/stars.vert", "stars/stars.frag");
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glBindVertexArray(0);
    return ok;
}

void StarfieldRenderer::rebuild(StarField& field, const dvec3& anchor) {
    anchorLy = anchor;
    std::vector<float> data;
    data.reserve(field.starCount() * 5);
    for (auto& sec : field.sectors())
        for (auto& s : sec->stars) {
            dvec3 p = s.posLy - anchor;
            data.push_back((float)p.x);
            data.push_back((float)p.y);
            data.push_back((float)p.z);
            data.push_back(s.lum);
            data.push_back(s.temp);
        }
    count_ = data.size() / 5;
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, data.size() * sizeof(float), data.data(), GL_DYNAMIC_DRAW);
}

void StarfieldRenderer::render(Renderer& r, const FrameView& v, StarField& field, float starGain, double cullNearLy) {
    const Galaxy* g = field.galaxy();
    if (!g) {
        count_ = 0;
        return;
    }
    dvec3 camLy = g->toLocalLy(v.camPos);
    bool changed = field.takeChanged();
    if (changed || g->id != galaxyId_ || glm::length(camLy - anchorLy) > 50.0) {
        galaxyId_ = g->id;
        rebuild(field, glm::round(camLy));
    }
    if (!count_) return;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    shader_.use();
    shader_.set("uCamAnchor", toF(camLy - anchorLy));
    shader_.set("uGalToWorld", mat3(glm::mat3_cast(g->orient)));
    shader_.set("uStarGain", starGain);
    shader_.set("uCullNear", (float)cullNearLy);
    glBindVertexArray(vao_);
    glDrawArrays(GL_POINTS, 0, (GLsizei)count_);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
}
