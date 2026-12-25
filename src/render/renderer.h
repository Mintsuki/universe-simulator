// Frame orchestration: HDR target, frame uniforms, bloom, auto exposure and
// tone mapping. Scene sub-renderers draw into the HDR target between
// beginScene() and endScene().
#pragma once

#include "gl/gl.h"
#include "core/math.h"
#include <vector>

struct FrameView {
    BigPos camPos;
    dmat3 camRot;       // camera -> world (columns: right, up, back)
    double fovY = 1.0;  // radians
    double nearPlane = 0.05;
    int width = 1, height = 1;
    double time = 0;    // wall time, seconds
    uint32_t frame = 0;

    mat4 proj, view, viewProj, invViewProj;
    float pixelSolidAngle = 1e-6f;
    // Camera-relative float position of a world point (metres).
    vec3 rel(const BigPos& p) const { return toF(p - camPos); }
    dvec3 relD(const BigPos& p) const { return p - camPos; }
    // Project a camera-relative point; returns false if behind the camera.
    bool project(const dvec3& rel, vec2& ndc) const;
};

class Renderer {
public:
    bool init();
    void resize(int w, int h);
    void beginScene(FrameView& v);
    // Matrices and frame uniforms of a view (part of beginScene).
    void setView(FrameView& v, float exposureValue);
    void endScene(); // bloom + tonemap into the default framebuffer
    void reloadShaders();

    float exposure() const { return exposure_; }
    float evBias = 0.0f;         // user exposure compensation (stops)
    bool autoExposure = true;
    float manualExposure = 1e-2f;
    float starGain = 1.0f;
    float bloomStrength = 0.06f;
    double incidentIrradiance = 0.0; // star irradiance at the camera, scene units (0 = none)
    double whiteLevel = 1.2; // what a white wall in that light comes out as (before tone mapping)
    // A sunlit body in open space, too small a disc for the metering to notice: how much it
    // counts (0..1), and the exposure right for it.
    double subjectWeight = 0.0, subjectExposure = 1.0;
    float saturation = 1.0f;
    vec3 whiteBalance{1.0f};     // gains adapting to the local star's colour
    float sharpen = 0.35f;

    const Texture& noise3D() const { return noise3D_; }
    // The same with mipmaps, for shaders that sample with an explicit footprint.
    const Texture& noise3DMip() const { return noise3DMip_; }
    // The slope of its first channel (rgb: x, y, z, 0.5 for level, 1 for 3 per cell), finer and so free of
    // corners; the same 16 cells to a side. Made when first asked for.
    const Texture& slope3D();
    const Texture& sceneColor() const { return hdrColor_; }
    const Texture& sceneDepth() const { return hdrDepth_; }
    GLuint sceneFbo() const { return hdrFbo_.id; }
    GLuint colorOnlyFbo() const { return colorFbo_.id; }
    GLuint fullscreenVao() const { return vao_; }
    int width() const { return w_; }
    int height() const { return h_; }
    void bindSceneFbo() const;
    void bindColorOnlyFbo() const;
    void drawFullscreen() const;
    // Copy of the depth buffer readable while drawing into the colour-only FBO.
    void snapshotDepth();
    const Texture& depthCopy() const { return depthCopy_; }

private:
    int w_ = 0, h_ = 0;
    GLuint ubo_ = 0, vao_ = 0;
    Texture hdrColor_, hdrDepth_, depthCopy_;
    Framebuffer hdrFbo_, colorFbo_, depthCopyFbo_;
    std::vector<Texture> bloom_;
    std::vector<Framebuffer> bloomFbo_;
    Texture lumTex_;
    Framebuffer lumFbo_;
    GLuint lumPbo_[3] = {0, 0, 0};
    uint32_t lumFrame_ = 0;
    Shader downsample_, upsample_, luminance_, tonemap_, fxaa_;
    Texture ldr_;          // tone-mapped image, luma in alpha
    Framebuffer ldrFbo_;
    Texture noise3D_, noise3DMip_, slope3D_;
    float exposure_ = 1e-2f;
    double lastTime_ = 0;
    double dt_ = 0.016;
    void buildNoise3D();
    void updateExposureFromReadback();
};
