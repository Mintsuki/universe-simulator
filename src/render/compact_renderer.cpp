#include "render/compact_renderer.h"
#include "render/system_renderer.h"
#include "system/system.h"
#include "system/compact.h"
#include "core/log.h"
#include <algorithm>

using namespace units;

bool CompactRenderer::init() {
    bool ok = shader_.loadGraphics("post/fullscreen.vert", "compact/compact.frag");
    glGenBuffers(1, &binSsbo_);
    glGenBuffers(1, &starSsbo_);
    std::vector<uint32_t> empty(6 * BINS * BINS + 1, 0);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, binSsbo_);
    glBufferData(GL_SHADER_STORAGE_BUFFER, empty.size() * 4, empty.data(), GL_DYNAMIC_DRAW);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, starSsbo_);
    glBufferData(GL_SHADER_STORAGE_BUFFER, 64, nullptr, GL_DYNAMIC_DRAW);
    lut_.create2D(256, 1, GL_R32F);
    lut_.wrap(GL_CLAMP_TO_EDGE);
    skyFbo_.create();
    return ok;
}

static bool isCompact(const Body& b) {
    return b.alive && b.type == BodyType::Star && (b.star.kind == StarKind::BlackHole || b.star.kind == StarKind::NeutronStar);
}

int CompactRenderer::prepare(Renderer& r, const FrameView& v, World& w, GalaxyRenderer& gal) {
    index_ = -1;
    if (!w.system) return -1;
    StarSystem& sys = *w.system;
    double pxAngle = 2.0 * std::tan(v.fovY * 0.5) / v.height, best = 0;
    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (!isCompact(b)) continue;
        double D = glm::length(sys.bodyPos((int)i) - v.camPos), M = compact::gravRadius(b.mass);
        // Worth it when the bending (Einstein ring), the disk or the beams show.
        double px = std::max(std::sqrt(4.0 * M / D), b.diskOuter / D) / pxAngle;
        if (px > 1.5 && px > best) { best = px; index_ = (int)i; }
    }
    if (index_ < 0) return -1;
    const Body& b = sys.bodies[index_];
    BigPos at = sys.bodyPos(index_);
    if (skyBody_ != b.id) {
        skyBody_ = b.id;
        skyFace_ = 6;
        captureSky(r, v, w, gal, at, 6);
    }
    // The stars streaming in around the object.
    size_t sig = w.stars.starCount() * 31 + w.stars.sectors().size();
    if (starsBody_ != b.id || (sig != starSig_ && v.frame - starFrame_ > 90)) {
        starsBody_ = b.id;
        starSig_ = sig;
        starFrame_ = v.frame;
        buildStars(w, at, sys.star.id);
    }
    return index_;
}

void CompactRenderer::captureSky(Renderer& r, const FrameView& v, World& w, GalaxyRenderer& gal, const BigPos& at, int faces) {
    const int S = 1024;
    if (!sky_.id) sky_.createCube(S, GL_R11F_G11F_B10F, 11);
    // Camera axes (right, up, back) of the GL cube map faces.
    static const dvec3 A[6][3] = {{{0, 0, -1}, {0, -1, 0}, {-1, 0, 0}}, {{0, 0, 1}, {0, -1, 0}, {1, 0, 0}},
                                  {{1, 0, 0}, {0, 0, 1}, {0, -1, 0}},   {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
                                  {{1, 0, 0}, {0, -1, 0}, {0, 0, -1}},  {{-1, 0, 0}, {0, -1, 0}, {0, 0, 1}}};
    for (int f = 0; f < 6 && faces > 0; f++, faces--) {
        FrameView fv = v;
        fv.camPos = at;
        fv.camRot = dmat3(A[f][0], A[f][1], A[f][2]);
        fv.fovY = PI * 0.5;
        fv.width = fv.height = S;
        r.setView(fv, SKY_EXPOSURE);
        glBindFramebuffer(GL_FRAMEBUFFER, skyFbo_.id);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, sky_.id, 0);
        glViewport(0, 0, S, S);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        gal.render(r, fv, w.universe, w.host ? &*w.host : nullptr);
    }
    sky_.bind(0);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    FrameView back = v;
    r.setView(back, r.exposure());
    r.bindSceneFbo();
}

static void cubeUv(const dvec3& d, int& face, double& u, double& w) {
    dvec3 a = glm::abs(d);
    if (a.x >= a.y && a.x >= a.z) { face = d.x > 0 ? 0 : 1; u = d.y / a.x; w = d.z / a.x; }
    else if (a.y >= a.z) { face = d.y > 0 ? 2 : 3; u = d.x / a.y; w = d.z / a.y; }
    else { face = d.z > 0 ? 4 : 5; u = d.x / a.z; w = d.y / a.z; }
}

void CompactRenderer::buildStars(World& w, const BigPos& at, uint64_t self) {
    struct S { vec4 dirFlux, temp; };
    struct Ref { uint32_t bin; uint32_t star; };
    std::vector<S> all;
    std::vector<Ref> refs;
    if (w.host) {
        dvec3 camLy = w.host->toLocalLy(at);
        dmat3 toWorld = glm::mat3_cast(w.host->orient);
        const double margin = 0.012; // stars near a bin's edge belong to both sides
        for (auto& sec : w.stars.sectors())
            for (auto& s : sec->stars) {
                if (s.id == self || s.lum <= 0.0f) continue;
                dvec3 rel = s.posLy - camLy;
                double d2 = glm::length2(rel);
                double flux = s.lum / (4.0 * PI * d2);
                if (flux < 4e-9) continue; // invisible even strongly magnified
                dvec3 d = toWorld * (rel / std::sqrt(d2));
                uint32_t id = (uint32_t)all.size();
                all.push_back({vec4(vec3(d), (float)flux), vec4(s.temp, 0, 0, 0)});
                int seen[4], ns = 0;
                dvec3 t1 = glm::normalize(glm::cross(std::abs(d.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), d)), t2 = glm::cross(d, t1);
                for (int k = 0; k < 9; k++) {
                    dvec3 q = d + t1 * (margin * (k % 3 - 1)) + t2 * (margin * (k / 3 - 1));
                    int f;
                    double u, x;
                    cubeUv(q, f, u, x);
                    int bx = std::clamp((int)((u * 0.5 + 0.5) * BINS), 0, BINS - 1), by = std::clamp((int)((x * 0.5 + 0.5) * BINS), 0, BINS - 1);
                    int bin = (f * BINS + by) * BINS + bx;
                    bool dup = false;
                    for (int j = 0; j < ns; j++) dup |= seen[j] == bin;
                    if (dup || ns == 4) continue;
                    seen[ns++] = bin;
                    refs.push_back({(uint32_t)bin, id});
                }
            }
    }
    std::vector<uint32_t> start(6 * BINS * BINS + 1, 0);
    for (auto& q : refs) start[q.bin + 1]++;
    for (size_t i = 1; i < start.size(); i++) start[i] += start[i - 1];
    std::vector<uint32_t> at2(start.begin(), start.end() - 1);
    std::vector<S> out(std::max<size_t>(refs.size(), 1));
    for (auto& q : refs) out[at2[q.bin]++] = all[q.star];
    // Brightest first within a bin, in case one holds more than the shader reads.
    for (size_t b = 0; b + 1 < start.size(); b++)
        std::sort(out.begin() + start[b], out.begin() + start[b + 1], [](const S& x, const S& y) { return x.dirFlux.w > y.dirFlux.w; });
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, binSsbo_);
    glBufferData(GL_SHADER_STORAGE_BUFFER, start.size() * 4, start.data(), GL_DYNAMIC_DRAW);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, starSsbo_);
    glBufferData(GL_SHADER_STORAGE_BUFFER, out.size() * sizeof(S), out.data(), GL_DYNAMIC_DRAW);
    LOGI("compact object sky: %zu stars in %zu bin entries", all.size(), refs.size());
}

bool CompactRenderer::behind(const World& w, const FrameView& v, int body) const {
    if (index_ < 0 || body == index_ || !w.system) return false;
    dvec3 h = w.system->bodyPos(index_) - v.camPos, o = w.system->bodyPos(body) - v.camPos;
    double D = glm::length(h);
    return glm::dot(o, h) / D > D; // beyond the plane through the object
}

// Metric of the Kerr-Schild coordinates: eta + f l l.
static double metric(const dvec4& a, const dvec4& b, double f, const dvec4& l) {
    return -a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w + f * glm::dot(l, a) * glm::dot(l, b);
}
static dvec4 lower(const dvec4& a, double f, const dvec4& l) {
    return dvec4(-a.x, a.y, a.z, a.w) + l * (f * glm::dot(l, a));
}

void CompactRenderer::render(Renderer& r, const FrameView& v, World& w, float starGain) {
    if (index_ < 0 || !w.system) return;
    StarSystem& sys = *w.system;
    const Body& b = sys.bodies[index_];
    const double M = compact::gravRadius(b.mass), tM = compact::gravTime(b.mass);
    const double a = b.star.kind == StarKind::BlackHole ? b.spin : std::min(b.spin, 0.3);
    dvec3 rel = v.camPos - sys.bodyPos(index_); // camera from the object
    double D = glm::length(rel);
    dmat3 toSpin = glm::transpose(glm::mat3_cast(b.axisFrame)); // spin axis to +z
    dvec3 x = toSpin * rel / M;

    // The camera hovers in place: its orthonormal tetrad in Kerr-Schild coordinates.
    double a2 = a * a, bb = glm::dot(x, x) - a2;
    double r2 = 0.5 * (bb + std::sqrt(bb * bb + 4.0 * a2 * x.z * x.z)), rr = std::sqrt(r2);
    dvec4 l(1.0, (rr * x.x + a * x.y) / (r2 + a2), (rr * x.y - a * x.x) / (r2 + a2), x.z / rr);
    double f = 2.0 * r2 * rr / (r2 * r2 + a2 * x.z * x.z);
    double f0 = std::min(f, 0.97); // (static observers exist outside the ergosphere only)
    dvec4 e0(1.0 / std::sqrt(1.0 - f0), 0, 0, 0);
    dvec3 n = glm::normalize(x);
    dvec3 t1 = glm::normalize(glm::cross(std::abs(n.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), n)), t2 = glm::cross(n, t1);
    dvec3 dirs[3] = {n, t1, t2};
    dvec4 leg[3];
    for (int k = 0; k < 3; k++) {
        dvec4 q(0.0, dirs[k].x, dirs[k].y, dirs[k].z);
        q += e0 * metric(q, e0, f, l);
        for (int j = 0; j < k; j++) q -= leg[j] * metric(q, leg[j], f, l);
        leg[k] = q / std::sqrt(std::max(metric(q, q, f, l), 1e-9));
    }
    dvec4 low[3];
    for (int k = 0; k < 3; k++) low[k] = lower(leg[k], f, l);
    auto axis = [&](const dvec3& u) { return vec4(low[0] * glm::dot(u, n) + low[1] * glm::dot(u, t1) + low[2] * glm::dot(u, t2)); };

    // Temperature of the disk over log radius.
    double rIn = b.diskOuter > 0 ? b.diskInner / M : 0.0, rOut = b.diskOuter / M;
    if (b.diskOuter > 0 && (lutBody_ != b.id || lutMdot_ != b.mdot || lutMass_ != b.mass)) {
        lutBody_ = b.id;
        lutMdot_ = b.mdot;
        lutMass_ = b.mass;
        std::vector<float> T(256);
        for (int i = 0; i < 256; i++)
            T[i] = (float)compact::diskTemperature(rIn * std::pow(rOut / rIn, (i + 0.5) / 256.0) * 1.001, a, b.mass, b.mdot);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, lut_.id);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 1, GL_RED, GL_FLOAT, T.data());
    }

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    r.snapshotDepth();
    r.bindColorOnlyFbo();
    shader_.use();
    shader_.set("uDepth", 0);
    r.depthCopy().bind(0);
    shader_.set("uKind", b.star.kind == StarKind::BlackHole ? 0 : 1);
    shader_.set("uSpin", (float)a);
    shader_.set("uWorldToSpin", mat3(toSpin));
    shader_.set("uCamX", vec3(x));
    shader_.set("uTet0", vec4(lower(e0, f, l)));
    shader_.set("uTetX", axis(dvec3(1, 0, 0)));
    shader_.set("uTetY", axis(dvec3(0, 1, 0)));
    shader_.set("uTetZ", axis(dvec3(0, 0, 1)));
    shader_.set("uObjDist", (float)D);
    shader_.set("uObjScale", (float)M);
    shader_.set("uPxAngle", (float)(2.0 * std::tan(v.fovY * 0.5) / v.height));
    shader_.set("uSky", 1);
    sky_.bind(1);
    shader_.set("uSkyGain", 1.0f / SKY_EXPOSURE);
    shader_.set("uSkyMag", 1.0f);
    shader_.set("uBinN", BINS);
    shader_.set("uStarGain", starGain);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, binSsbo_);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, starSsbo_);

    // The rest of the system behind it.
    const double sunRadiance = SIGMA_SB * std::pow(T_SUN, 4.0) / PI * W_TO_SCENE;
    vec4 pos[8], col[8];
    float flux[8];
    int nb = 0;
    for (size_t i = 0; i < sys.bodies.size() && nb < 8; i++) {
        const Body& o = sys.bodies[i];
        if (!o.alive || !behind(w, v, (int)i)) continue;
        dvec3 d = sys.bodyPos((int)i) - sys.bodyPos(index_);
        double od = glm::length(d);
        // Never smaller than a pixel or so.
        double pxA = 2.0 * std::tan(v.fovY * 0.5) / v.height, R = std::max(o.radius, od * pxA * 0.7);
        double radiance, shrink = o.radius * o.radius / (R * R);
        vec3 c;
        if (o.type == BodyType::Star) {
            radiance = o.luminosity / (4.0 * PI * o.radius * o.radius) / PI * W_TO_SCENE;
            c = blackbodyColor(o.temperature);
        } else {
            radiance = o.albedo * sys.irradiance(o.pos) / PI * 0.5 * W_TO_SCENE;
            c = isRocky(o.type) ? o.surf.rockColor : o.surf.bandColors[0];
            c /= std::max(std::max(c.r, c.g), std::max(c.b, 1e-3f));
        }
        pos[nb] = vec4(vec3(toSpin * d / M), (float)(R / M));
        col[nb] = vec4(c, (float)(radiance * shrink));
        flux[nb++] = 0.0f;
    }
    shader_.set("uBodyCount", nb);
    if (nb) {
        shader_.setArr("uBodyPos", pos, nb);
        shader_.setArr("uBodyCol", col, nb);
        shader_.setArr("uBodyFlux", flux, nb);
    }

    // Disk: how each octave of radius has turned, and how clearly its swirls can
    // be followed at this pace of time.
    shader_.set("uDisk", vec2((float)rIn, (float)(b.diskOuter > 0 ? rOut : 0.0)));
    shader_.set("uDiskT", 2);
    lut_.bind(2);
    shader_.set("uSunRad", (float)sunRadiance);
    shader_.set("uDiskGain", diskGain);
    double dtSim = std::abs(w.simTime - lastSim_);
    lastSim_ = w.simTime;
    vec4 zone[20];
    for (int k = 0; k < 20; k++) {
        double rk = std::pow(2.0, k + 0.5), om = 1.0 / (std::pow(rk, 1.5) + a) / tM;
        double turns = w.simTime * om / (3.0 * TAU), ep = std::floor(turns);
        double step = om * dtSim;
        zone[k] = vec4((float)std::fmod(w.simTime * om, TAU), (float)(turns - ep), (float)(std::fmod(ep, 64.0) * 7.13),
                       (float)std::exp(-step * step * 0.8));
    }
    shader_.setArr("uZone", zone, 20);
    shader_.set("uNoise3D", 5);
    r.noise3DMip().bind(5);

    // Jets along the spin; beams of a pulsar along its tilted, turning magnetic axis.
    dvec3 mag(0, 0, 1);
    double omega = TAU / std::max(std::abs(b.rotPeriod), 1e-4);
    if (b.star.kind == StarKind::NeutronStar) {
        double ph = std::fmod(w.simTime * omega, TAU);
        mag = dvec3(std::sin(b.magTilt) * std::cos(ph), std::sin(b.magTilt) * std::sin(ph), std::cos(b.magTilt));
        shader_.set("uJet", vec4(0.05f, 0.0f, b.jet * 0.08f * (float)compact::visibleRadiance(b.temperature), 6000.0f));
        shader_.set("uJetCol", vec3(0.45f, 0.6f, 1.0f));
    } else {
        shader_.set("uJet", vec4(0.045f, 0.92f, b.jet * 0.12f * (float)compact::visibleRadiance(b.diskOuter > 0 ? compact::diskTemperature(compact::isco(a) * 2.0, a, b.mass, b.mdot) : 0.0),
                                 (float)std::max(rOut * 3.0, 4000.0)));
        shader_.set("uJetCol", vec3(0.55f, 0.65f, 1.0f));
    }
    shader_.set("uJetAxis", vec3(mag));
    shader_.set("uJetTime", (float)std::fmod(w.simTime / (tM * 400.0), 1024.0));
    shader_.set("uMagAxis", vec3(mag));
    shader_.set("uStarR", (float)(b.radius / M));
    shader_.set("uStarT", (float)b.temperature);
    shader_.set("uStarOmega", (float)(omega * tM));
    shader_.set("uSpotT", (float)(b.temperature * 2.6));
    shader_.set("uSpotCos", (float)std::cos(0.22));
    r.drawFullscreen();
    r.bindSceneFbo();
}
