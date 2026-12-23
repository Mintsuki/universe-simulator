#include <chrono>
#include "gl/gl.h"
#include "core/log.h"

#include <fstream>
#include <sstream>
#include <filesystem>
#include <set>

static std::string g_shaderDir;

std::string shaderDir() {
    if (!g_shaderDir.empty()) return g_shaderDir;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    std::vector<fs::path> candidates;
    if (const char* env = getenv("UNIVERSE_SHADER_DIR")) candidates.push_back(env);
    if (!ec) {
        candidates.push_back(exe.parent_path() / "shaders");
        candidates.push_back(exe.parent_path().parent_path() / "shaders");
    }
    candidates.push_back(SHADER_DIR);
    for (auto& c : candidates) {
        if (fs::exists(c / "common" / "common.glsl", ec)) { g_shaderDir = c.string(); return g_shaderDir; }
    }
    g_shaderDir = SHADER_DIR;
    return g_shaderDir;
}

void setShaderDir(const std::string& dir) { g_shaderDir = dir; }

static bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

static std::string resolveIncludes(const std::string& path, std::set<std::string>& seen, int depth) {
    std::string src;
    std::string full = shaderDir() + "/" + path;
    if (!readFile(full, src)) {
        LOGE("cannot read shader file %s", full.c_str());
        return "";
    }
    if (depth > 16) return src;
    std::istringstream in(src);
    std::string line, out;
    int lineNo = 0;
    while (std::getline(in, line)) {
        lineNo++;
        size_t p = line.find("#include");
        if (p != std::string::npos && line.find_first_not_of(" \t") == p) {
            size_t q1 = line.find('"', p), q2 = line.find('"', q1 + 1);
            std::string inc = line.substr(q1 + 1, q2 - q1 - 1);
            if (!seen.count(inc)) {
                seen.insert(inc);
                out += resolveIncludes(inc, seen, depth + 1);
            }
            out += "\n";
            continue;
        }
        out += line;
        out += '\n';
    }
    return out;
}

std::string loadShaderSource(const std::string& path) {
    std::set<std::string> seen;
    return resolveIncludes(path, seen, 0);
}

Shader::~Shader() {
    if (prog_) glDeleteProgram(prog_);
}

static GLuint compileStage(GLenum type, const std::string& name, const std::string& body, const std::string& defines) {
    std::string src = "#version 430 core\n" + defines + "\n#line 1\n" + body;
    GLuint s = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
        std::string logs(len + 1, '\0');
        glGetShaderInfoLog(s, len, nullptr, logs.data());
        LOGE("shader compile error in %s:\n%s", name.c_str(), logs.c_str());
        glDeleteShader(s);
        return 0;
    }
    return s;
}

bool Shader::build() {
    std::vector<GLuint> shaders;
    for (auto& [type, path] : stages_) {
        std::string body = loadShaderSource(path);
        if (body.empty()) return false;
        GLuint s = compileStage(type, path, body, defines_);
        if (!s) {
            for (GLuint x : shaders) glDeleteShader(x);
            return false;
        }
        shaders.push_back(s);
    }
    GLuint p = glCreateProgram();
    for (GLuint s : shaders) glAttachShader(p, s);
    glLinkProgram(p);
    for (GLuint s : shaders) glDeleteShader(s);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
        std::string logs(len + 1, '\0');
        glGetProgramInfoLog(p, len, nullptr, logs.data());
        LOGE("shader link error (%s):\n%s", stages_[0].second.c_str(), logs.c_str());
        glDeleteProgram(p);
        return false;
    }
    if (prog_) glDeleteProgram(prog_);
    prog_ = p;
    locs_.clear();
    return true;
}

bool Shader::loadGraphics(const std::string& vs, const std::string& fs, const std::string& defines) {
    stages_ = {{GL_VERTEX_SHADER, vs}, {GL_FRAGMENT_SHADER, fs}};
    defines_ = defines;
    return build();
}

bool Shader::loadCompute(const std::string& cs, const std::string& defines) {
    stages_ = {{GL_COMPUTE_SHADER, cs}};
    defines_ = defines;
    return build();
}

bool Shader::reload() { return build(); }

GLint Shader::loc(const char* name) {
    auto it = locs_.find(name);
    if (it != locs_.end()) return it->second;
    GLint l = glGetUniformLocation(prog_, name);
    locs_[name] = l;
    return l;
}

void Texture::create2D(int w_, int h_, GLenum fmt, int levels) {
    release();
    target = GL_TEXTURE_2D;
    w = w_; h = h_; d = 1;
    glGenTextures(1, &id);
    glBindTexture(target, id);
    glTexStorage2D(target, levels, fmt, w, h);
    filter(levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR, GL_LINEAR);
    wrap(GL_CLAMP_TO_EDGE);
}

void Texture::create2DArray(int w_, int h_, int layers, GLenum fmt, int levels) {
    release();
    target = GL_TEXTURE_2D_ARRAY;
    w = w_; h = h_; d = layers;
    glGenTextures(1, &id);
    glBindTexture(target, id);
    glTexStorage3D(target, levels, fmt, w, h, layers);
    filter(levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR, GL_LINEAR);
    wrap(GL_CLAMP_TO_EDGE);
}

void Texture::createCube(int size, GLenum fmt, int levels) {
    release();
    target = GL_TEXTURE_CUBE_MAP;
    w = h = size; d = 6;
    glGenTextures(1, &id);
    glBindTexture(target, id);
    glTexStorage2D(target, levels, fmt, size, size);
    filter(levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR, GL_LINEAR);
    wrap(GL_CLAMP_TO_EDGE);
}

void Texture::create3D(int w_, int h_, int d_, GLenum fmt, int levels) {
    release();
    target = GL_TEXTURE_3D;
    w = w_; h = h_; d = d_;
    glGenTextures(1, &id);
    glBindTexture(target, id);
    glTexStorage3D(target, levels, fmt, w, h, d);
    filter(levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR, GL_LINEAR);
    wrap(GL_REPEAT);
}

void Texture::filter(GLenum minF, GLenum magF) {
    glBindTexture(target, id);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, minF);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, magF);
}

void Texture::wrap(GLenum mode) {
    glBindTexture(target, id);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, mode);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, mode);
    glTexParameteri(target, GL_TEXTURE_WRAP_R, mode);
}

void Framebuffer::create() {
    if (!id) glGenFramebuffers(1, &id);
}

void Framebuffer::attach(GLenum attachment, const Texture& t, int level, int layer) {
    glBindFramebuffer(GL_FRAMEBUFFER, id);
    if (layer >= 0) {
        if (t.target == GL_TEXTURE_CUBE_MAP)
            glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_CUBE_MAP_POSITIVE_X + layer, t.id, level);
        else
            glFramebufferTextureLayer(GL_FRAMEBUFFER, attachment, t.id, level, layer);
    } else {
        glFramebufferTexture(GL_FRAMEBUFFER, attachment, t.id, level);
    }
}

bool Framebuffer::complete() {
    glBindFramebuffer(GL_FRAMEBUFFER, id);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) {
        LOGE("framebuffer incomplete: 0x%x", st);
        return false;
    }
    return true;
}

void glCheck(const char* where) {
    GLenum e;
    while ((e = glGetError()) != GL_NO_ERROR) LOGE("GL error 0x%x at %s", e, where);
}

GLuint makeFullscreenVAO() {
    GLuint vao;
    glGenVertexArrays(1, &vao);
    return vao;
}

static int g_profileFrames = 0; // left to measure for the script command `passes`
static std::string g_profileLabel;
static bool g_profileFresh = false;
void gpuProfileRun(int frames, const std::string& label) {
    g_profileFrames = frames;
    g_profileLabel = label;
    g_profileFresh = true;
}

void gpuProfile(const char* pass) {
    static const bool always = getenv("PROFILE") != nullptr;
    if (!always && g_profileFrames <= 0) return;
    using clock = std::chrono::steady_clock;
    static clock::time_point last = clock::now(), report = last;
    static std::vector<std::pair<std::string, double>> sums;
    static int frames = 0;
    glFinish();
    if (g_profileFresh) { // (from the start of a frame)
        if (std::string(pass) != "present") return;
        g_profileFresh = false;
        sums.clear();
        frames = 0;
        last = report = clock::now();
        return;
    }
    auto now = clock::now();
    double ms = std::chrono::duration<double, std::milli>(now - last).count();
    last = now;
    if (ms > 100.0) LOGI("slow pass: %s took %.0f ms", pass, ms);
    bool found = false;
    for (auto& [n, t] : sums)
        if (n == pass) { t += ms; found = true; }
    if (!found) sums.push_back({pass, ms});
    if (std::string(pass) == "present") frames++;
    const bool asked = g_profileFrames > 0;
    if (asked ? frames >= g_profileFrames : std::chrono::duration<double>(now - report).count() > 2.0 && frames) {
        std::string s;
        for (auto& [n, t] : sums) {
            char buf[64];
            snprintf(buf, sizeof buf, "%s %.1f  ", n.c_str(), t / frames);
            s += buf;
            t = 0;
        }
        LOGI("%s (ms): %s all %.1f", asked ? ("passes " + g_profileLabel).c_str() : "profile", s.c_str(), std::chrono::duration<double, std::milli>(now - report).count() / frames);
        g_profileFrames = 0;
        frames = 0;
        report = now;
    }
}
