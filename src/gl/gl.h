// Thin OpenGL helpers: shader programs with #include support, textures, FBOs.
#pragma once

#include <epoxy/gl.h>
#include <string>
#include <vector>
#include <unordered_map>
#include "core/math.h"

std::string shaderDir();
std::string loadShaderSource(const std::string& path); // resolves #include "x"

class Shader {
public:
    Shader() = default;
    ~Shader();
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    // Each stage is a file path relative to the shader directory; "defines" are
    // inserted after the #version line.
    bool loadGraphics(const std::string& vs, const std::string& fs, const std::string& defines = "");
    bool loadCompute(const std::string& cs, const std::string& defines = "");
    bool reload();

    void use() const { glUseProgram(prog_); }
    GLuint id() const { return prog_; }
    GLint loc(const char* name);

    void set(const char* n, int v) { glUniform1i(loc(n), v); }
    void set(const char* n, unsigned v) { glUniform1ui(loc(n), v); }
    void set(const char* n, float v) { glUniform1f(loc(n), v); }
    void set(const char* n, double v) { glUniform1f(loc(n), (float)v); }
    void set(const char* n, const vec2& v) { glUniform2fv(loc(n), 1, &v.x); }
    void set(const char* n, const vec3& v) { glUniform3fv(loc(n), 1, &v.x); }
    void set(const char* n, const vec4& v) { glUniform4fv(loc(n), 1, &v.x); }
    void set(const char* n, const ivec2& v) { glUniform2iv(loc(n), 1, &v.x); }
    void set(const char* n, const ivec3& v) { glUniform3iv(loc(n), 1, &v.x); }
    void set(const char* n, const mat3& m) { glUniformMatrix3fv(loc(n), 1, GL_FALSE, &m[0][0]); }
    void set(const char* n, const mat4& m) { glUniformMatrix4fv(loc(n), 1, GL_FALSE, &m[0][0]); }
    void setArr(const char* n, const vec3* v, int count) { glUniform3fv(loc(n), count, &v[0].x); }
    void setArr(const char* n, const vec4* v, int count) { glUniform4fv(loc(n), count, &v[0].x); }
    void setArr(const char* n, const ivec3* v, int count) { glUniform3iv(loc(n), count, &v[0].x); }
    void setArr(const char* n, const float* v, int count) { glUniform1fv(loc(n), count, v); }

private:
    GLuint prog_ = 0;
    std::vector<std::pair<GLenum, std::string>> stages_;
    std::string defines_;
    std::unordered_map<std::string, GLint> locs_;
    bool build();
};

struct Texture {
    GLuint id = 0;
    GLenum target = GL_TEXTURE_2D;
    int w = 0, h = 0, d = 0;
    Texture() = default;
    ~Texture() { release(); }
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;
    Texture(Texture&& o) noexcept { *this = std::move(o); }
    Texture& operator=(Texture&& o) noexcept {
        if (this != &o) {
            release();
            id = o.id; target = o.target; w = o.w; h = o.h; d = o.d;
            o.id = 0;
        }
        return *this;
    }
    void release() { if (id) glDeleteTextures(1, &id); id = 0; }
    void create2D(int w, int h, GLenum internalFmt, int levels = 1);
    void create2DArray(int w, int h, int layers, GLenum internalFmt, int levels = 1);
    void createCube(int size, GLenum internalFmt, int levels = 1);
    void create3D(int w, int h, int d, GLenum internalFmt, int levels = 1);
    void filter(GLenum minF, GLenum magF);
    void wrap(GLenum mode);
    void bind(int unit) const { glActiveTexture(GL_TEXTURE0 + unit); glBindTexture(target, id); }
};

struct Framebuffer {
    GLuint id = 0;
    Framebuffer() = default;
    ~Framebuffer() { if (id) glDeleteFramebuffers(1, &id); }
    Framebuffer(const Framebuffer&) = delete;
    Framebuffer& operator=(const Framebuffer&) = delete;
    Framebuffer(Framebuffer&& o) noexcept : id(o.id) { o.id = 0; }
    Framebuffer& operator=(Framebuffer&& o) noexcept {
        if (this != &o) {
            if (id) glDeleteFramebuffers(1, &id);
            id = o.id;
            o.id = 0;
        }
        return *this;
    }
    void create();
    void attach(GLenum attachment, const Texture& t, int level = 0, int layer = -1);
    bool complete();
    void bind() const { glBindFramebuffer(GL_FRAMEBUFFER, id); }
};

void glCheck(const char* where);
// Frame profiler (PROFILE=1 in the environment): waits for the GPU and charges the
// time since the last call to a named pass; averages are logged every 2 seconds.
void gpuProfile(const char* pass);
void gpuProfileRun(int frames, const std::string& label); // measure the next frames, then log the mean
void setShaderDir(const std::string& dir); // (reload the shaders after it)
GLuint makeFullscreenVAO();
