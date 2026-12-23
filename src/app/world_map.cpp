#include "app/world_map.h"
#include "core/jobs.h"
#include "core/log.h"
#include "planet/weather.h"
#include "render/planet_renderer.h"
#include "system/system.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace units;

static constexpr double DEG = 180.0 / PI;

const char* WorldMap::viewName(int v) {
    static const char* n[VIEWS] = {"Physical", "Elevation", "Drainage basins", "Rivers", "Temperature", "Moisture", "Climate zones", "Tectonic plates", "Weather now"};
    return v >= 0 && v < VIEWS ? n[v] : "?";
}

bool WorldMap::mappable(const Body& b) { return b.alive && isRocky(b.type); }

static dvec3 dirAt(double lat, double lon) {
    double la = lat / DEG, lo = lon / DEG;
    return dvec3(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
}
static double latOf(const dvec3& d) { return std::asin(std::clamp(d.z / glm::length(d), -1.0, 1.0)) * DEG; }
static double lonOf(const dvec3& d) { return std::atan2(d.y, d.x) * DEG; }
static float ramp(float a, float b, float x) { return std::clamp((x - a) / (b - a), 0.0f, 1.0f); }

struct Stop {
    float at;
    vec3 c;
};
template <size_t N> static vec3 gradient(const Stop (&s)[N], float x) {
    if (x <= s[0].at) return s[0].c;
    for (size_t i = 1; i < N; i++)
        if (x < s[i].at) return glm::mix(s[i - 1].c, s[i].c, (x - s[i - 1].at) / (s[i].at - s[i - 1].at));
    return s[N - 1].c;
}
// Depth and height as shares of the greatest ones.
static const Stop SEA[] = {{-1.0f, {0.03f, 0.09f, 0.26f}}, {-0.5f, {0.08f, 0.24f, 0.48f}}, {-0.12f, {0.25f, 0.50f, 0.70f}}, {0.0f, {0.62f, 0.81f, 0.88f}}};
static const Stop LAND[] = {{0.0f, {0.33f, 0.56f, 0.33f}}, {0.06f, {0.52f, 0.68f, 0.38f}}, {0.16f, {0.82f, 0.79f, 0.50f}}, {0.34f, {0.74f, 0.56f, 0.33f}}, {0.6f, {0.54f, 0.36f, 0.26f}}, {0.82f, {0.66f, 0.62f, 0.60f}}, {1.0f, {0.98f, 0.98f, 0.98f}}};
static const Stop HEAT[] = {{-50, {0.35f, 0.15f, 0.50f}}, {-25, {0.20f, 0.30f, 0.75f}}, {-8, {0.35f, 0.65f, 0.90f}}, {0, {0.85f, 0.95f, 0.98f}}, {8, {0.55f, 0.80f, 0.55f}}, {18, {0.95f, 0.88f, 0.45f}}, {27, {0.92f, 0.50f, 0.22f}}, {40, {0.62f, 0.10f, 0.12f}}};
static const Stop WET[] = {{0.0f, {0.86f, 0.74f, 0.50f}}, {0.2f, {0.92f, 0.86f, 0.62f}}, {0.4f, {0.72f, 0.82f, 0.52f}}, {0.6f, {0.35f, 0.66f, 0.45f}}, {0.8f, {0.13f, 0.47f, 0.52f}}, {1.0f, {0.08f, 0.24f, 0.48f}}};

struct Zone {
    const char* name;
    vec3 c;
};
static const Zone ZONES[] = {{"Ice", {0.93f, 0.95f, 0.98f}}, {"Tundra", {0.66f, 0.72f, 0.70f}}, {"Boreal forest", {0.25f, 0.45f, 0.42f}}, {"Cold steppe", {0.72f, 0.70f, 0.52f}}, {"Cold desert", {0.78f, 0.72f, 0.64f}},
                             {"Temperate forest", {0.30f, 0.60f, 0.30f}}, {"Grassland", {0.70f, 0.78f, 0.42f}}, {"Hot desert", {0.93f, 0.80f, 0.52f}}, {"Savanna", {0.85f, 0.70f, 0.30f}}, {"Tropical forest", {0.08f, 0.42f, 0.20f}}};
static int zoneOf(float temp, float moist) {
    if (temp < -12.0f) return 0;
    if (temp < -3.0f) return 1;
    if (temp < 5.0f) return moist < 0.22f ? 4 : moist < 0.42f ? 3 : 2;
    if (temp < 18.0f) return moist < 0.22f ? 4 : moist < 0.45f ? 6 : 5;
    return moist < 0.25f ? 7 : moist < 0.58f ? 8 : 9;
}

// Well apart from each other, and the same for the same number.
static vec3 numbered(int k, float sat, float val) {
    float h = std::fmod(k * 0.618034f + 0.07f, 1.0f) * 6.0f, f = h - std::floor(h);
    float p = val * (1 - sat), q = val * (1 - sat * f), t = val * (1 - sat * (1 - f));
    switch ((int)h) {
    case 0: return {val, t, p};
    case 1: return {q, val, p};
    case 2: return {p, val, t};
    case 3: return {p, q, val};
    case 4: return {t, p, val};
    default: return {val, p, q};
    }
}

void WorldMap::look(double lat, double lon, double zoom) {
    lat_ = lat;
    lon_ = lon;
    zoom_ = std::clamp(zoom, 1.0, 180.0);
}

// Looks up the ground for every pixel of a region, in the background.
void WorldMap::request(const Region& r, std::shared_ptr<PlanetMacro> m) {
    wanted_ = r;
    job_ = std::make_shared<Job>();
    job_->region = r;
    job_->macro = std::move(m);
    job_->serial = ++wantSerial_;
    std::shared_ptr<Job> j = job_;
    JobSystem::get().submit([j]() {
        const Region& r = j->region;
        const PlanetMacro& m = *j->macro;
        const Geography& geo = m.geo;
        const int N = m.N;
        j->ground.resize((size_t)r.w * r.h);
        const float texel = (float)(r.degPerPx / DEG * m.shape.radius);
        JobSystem::get().parallelFor(r.h, [&](int y) {
            double lat = r.lat1 - (y + 0.5) * r.degPerPx;
            for (int x = 0; x < r.w; x++) {
                Ground& g = j->ground[(size_t)y * r.w + x];
                g = Ground{0, -1e9f, 0, 0, 0, 0, -1, 0, 0};
                if (std::abs(lat) > 90.0) continue;
                dvec3 d = dirAt(lat, r.lon0 + (x + 0.5) * r.degPerPx);
                double w;
                g.h = (float)m.height(d, &w, texel, 99, false);
                g.water = (float)w;
                vec4 m0, m1, m2;
                m.sample(d, m0, m1, m2);
                g.temp = m1.x - 6.5e-3f * (std::max(g.h, 0.0f) - std::max(m0.x, 0.0f));
                g.moist = std::clamp(m1.y, 0.0f, 1.0f);
                g.salt = m2.x;
                g.marsh = m2.y;
                if (geo.basinOf.empty() && geo.plateOf.empty()) continue;
                int f;
                double a, b;
                sphereToCube(d, f, a, b);
                double cx = (a + 1.0) * 0.5 * N - 0.5, cy = (b + 1.0) * 0.5 * N - 0.5;
                int ix = std::clamp((int)std::floor(cx), 0, N - 2), iy = std::clamp((int)std::floor(cy), 0, N - 2);
                double fx = std::clamp(cx - ix, 0.0, 1.0), fy = std::clamp(cy - iy, 0.0, 1.0);
                int c[4];
                double wt[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
                for (int k = 0; k < 4; k++) c[k] = (f * N + iy + (k >> 1)) * N + ix + (k & 1);
                // The basin with the most of the four cells around, so that divides are smooth.
                if (!geo.basinOf.empty()) {
                    double best = -1.0;
                    for (int k = 0; k < 4; k++) {
                        if (geo.basinOf[c[k]] < 0) continue;
                        double s = 0.0;
                        for (int q = 0; q < 4; q++)
                            if (geo.basinOf[c[q]] == geo.basinOf[c[k]]) s += wt[q];
                        if (s > best) best = s, g.basin = geo.basinOf[c[k]];
                    }
                }
                if (!geo.plateOf.empty()) {
                    int k = (int)(std::max_element(wt, wt + 4) - wt);
                    g.plate = geo.plateOf[c[k]];
                    double e = 0.0;
                    for (int q = 0; q < 4; q++) e += wt[q] * geo.plateEdge[c[q]];
                    g.edge = (int8_t)std::lround(e);
                }
            }
        });
        j->done = true;
    }, 0);
}

// Where the sun stood a few hours ago: the ground is warmest later than noon.
static dvec3 lagging(const Body& b, const dvec3& sunB) {
    double a = (b.rotPeriod >= 0 ? 1.0 : -1.0) * PI / 4.0;
    return dvec3(sunB.x * std::cos(a) - sunB.y * std::sin(a), sunB.x * std::sin(a) + sunB.y * std::cos(a), sunB.z);
}

// (As in airmass.glsl.)
float WorldMap::warmth(const Body& b, const Ground& g, const dvec3& d, double lat, const weather::Season* se, const dvec3& sunLag, double swing) const {
    (void)b;
    const bool wet = g.h < g.water;
    float t = 0.0f;
    if (se) {
        vec4 s = se->at(lat / DEG);
        t = wet ? (g.water > 1.0f ? s.z : s.y) : s.x;
    }
    if (!wet) t += (float)(swing * (1.0 - 0.6 * g.moist) * (std::clamp(glm::dot(d, sunLag), -0.4, 1.0) - 0.22));
    return t;
}

vec3 WorldMap::colourOf(const Body& b, const Ground& g, float temp) const {
    const SurfaceParams& s = b.surf;
    const bool wet = g.h < g.water;
    const float top = std::max(highestM_, 100.0f), deep = std::max(-lowestM_, 100.0f);
    const bool earthlike = b.type == BodyType::Terrestrial || b.type == BodyType::Ocean;
    auto muted = [&]() { return wet ? vec3(0.55f, 0.66f, 0.74f) : vec3(0.86f, 0.85f, 0.81f); };
    switch (view) {
    case Elevation:
        return wet ? gradient(SEA, (g.h - g.water) / deep) : gradient(LAND, s.liquid ? g.h / top : (g.h - lowestM_) / std::max(top - lowestM_, 100.0f));
    case Basins:
        if (g.basin < 0 || (wet && g.water < 1.0f)) return muted();
        if (wet) return vec3(0.35f, 0.55f, 0.75f);
        {
            bool big = g.basin < 60;
            vec3 k = numbered(g.basin, big ? 0.42f : 0.12f, big ? 0.88f : 0.80f);
            if (pickBasin_ >= 0) k = g.basin == pickBasin_ ? glm::mix(k, vec3(1.0f, 0.75f, 0.2f), 0.6f) : glm::mix(k, vec3(0.8f), 0.75f);
            return k;
        }
    case Rivers: return muted();
    case Temperature: return gradient(HEAT, temp);
    case Moisture: return wet ? vec3(0.45f, 0.55f, 0.65f) : gradient(WET, g.moist);
    case Climate: return wet ? muted() : ZONES[zoneOf(g.temp, g.moist)].c;
    case Plates: {
        vec3 k = glm::mix(numbered(g.plate, 0.4f, 0.85f), muted(), wet ? 0.45f : 0.1f);
        float e = g.edge / 100.0f;
        return glm::mix(k, e > 0 ? vec3(0.80f, 0.12f, 0.10f) : vec3(0.10f, 0.35f, 0.85f), std::clamp(std::abs(e) * 1.6f, 0.0f, 0.9f));
    }
    default: break;
    }
    // Physical, and under the weather: much as it looks from above.
    vec3 k;
    if (wet) {
        k = glm::mix(vec3(0.30f, 0.55f, 0.66f), glm::max(s.liquidColor * 2.2f, vec3(0.05f, 0.13f, 0.28f)), std::sqrt(std::clamp((g.water - g.h) / 3500.0f, 0.0f, 1.0f)));
        if (s.liquid == 1) k = glm::mix(k, s.iceColor, ramp(-1.0f, -5.0f, temp));
    } else if (earthlike) {
        float desert = ramp(0.38f, 0.18f, g.moist) * ramp(-2.0f, 14.0f, temp);
        k = glm::mix(s.rockColor * 1.1f, s.sandColor, desert);
        if (s.life) {
            float veg = ramp(0.2f, 0.5f, g.moist) * ramp(-9.0f, 5.0f, temp), forest = ramp(0.42f, 0.7f, g.moist) * ramp(-2.0f, 7.0f, temp);
            k = glm::mix(k, glm::mix(s.vegColor * 2.4f + vec3(0.12f, 0.11f, 0.02f), s.vegColor * 1.6f, forest), veg);
        }
        k = glm::mix(k, vec3(0.33f, 0.45f, 0.30f), std::clamp(g.marsh, 0.0f, 1.0f) * 0.5f);
        k = glm::mix(k, vec3(0.92f, 0.91f, 0.88f), ramp(0.3f, 0.8f, g.salt));
        k = glm::mix(k, s.iceColor, ramp(-4.0f, -11.0f, temp));
    } else {
        float up = (g.h - lowestM_) / std::max(highestM_ - lowestM_, 100.0f);
        k = glm::mix(s.rockColor2, b.type == BodyType::Ice ? s.iceColor : b.type == BodyType::Desert || b.type == BodyType::Titan ? s.sandColor : s.rockColor, std::clamp(0.25f + up * 0.8f, 0.0f, 1.0f));
        if (b.type == BodyType::Desert) k = glm::mix(k, s.iceColor, ramp(-85.0f, -110.0f, temp));
    }
    if (view == Weather) k *= 0.8f; // (clouds and rain are laid over it)
    return k;
}

void WorldMap::colour(const Context& c, const Body& b, const dvec3& sunB) {
    const Region& r = shown_->region;
    const std::vector<Ground>& G = shown_->ground;
    pixels_.resize((size_t)r.w * r.h * 4);
    const float metres = (float)(r.degPerPx / DEG * b.radius);
    const weather::Season* se = c.planets->season(b.id);
    const dvec3 lag = lagging(b, sunB);
    // (Snow and plants do not mind the time of day.)
    const double swing = view == Temperature ? PlanetRenderer::daySwing(b) : 0.0;
    const bool now = now_ && (view == Physical || view == Temperature || view == Weather);
    const float shade = view == Elevation || view == Physical ? 1.0f : view == Weather ? 0.6f : 0.55f;
    const float step = highestM_ > 5000 ? 1000.0f : 500.0f;
    JobSystem::get().parallelFor(r.h, [&](int y) {
        double lat = r.lat1 - (y + 0.5) * r.degPerPx;
        for (int x = 0; x < r.w; x++) {
            size_t i = (size_t)y * r.w + x;
            const Ground& g = G[i];
            uint8_t* p = &pixels_[i * 4];
            p[3] = 255;
            if (std::abs(lat) > 90.0) {
                p[0] = p[1] = p[2] = 24;
                continue;
            }
            double lon = r.lon0 + (x + 0.5) * r.degPerPx;
            vec3 k = colourOf(b, g, now ? g.temp + warmth(b, g, dirAt(lat, lon), lat, se, lag, swing) : g.temp);
            // Lit from the north-west; the finer the map, the gentler the slopes it can show.
            const Ground &e = G[(size_t)y * r.w + std::min(x + 1, r.w - 1)], &s = G[(size_t)std::min(y + 1, r.h - 1) * r.w + x];
            float hg = std::max(g.h, g.water), he = std::max(e.h, e.water), hs = std::max(s.h, s.water);
            if (view == Elevation && g.h < g.water) hg = g.h, he = e.h, hs = s.h;
            float slope = ((hg - he) + (hg - hs)) / std::max(metres, 1.0f) * std::clamp(metres / 900.0f, 1.0f, 14.0f);
            k *= 1.0f - std::clamp(slope * 2.2f, -0.35f, 0.5f) * shade;
            if (view == Elevation && contours_ && (std::floor(hg / step) != std::floor(he / step) || std::floor(hg / step) != std::floor(hs / step))) k *= 0.78f;
            if ((view == Basins && (g.basin != e.basin || g.basin != s.basin)) || (view == Climate && g.h >= g.water && zoneOf(g.temp, g.moist) != zoneOf(e.temp, e.moist)) ||
                (view == Plates && (g.plate != e.plate || g.plate != s.plate)))
                k *= 0.55f;
            // Coasts, where the colours do not show them.
            if (view >= Basins && view != Weather && (g.h < g.water) != (e.h < e.water)) k *= 0.5f;
            if (view >= Basins && view != Weather && (g.h < g.water) != (s.h < s.water)) k *= 0.5f;
            for (int q = 0; q < 3; q++) p[q] = (uint8_t)(std::clamp(k[q], 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    });
    if (image_.w != r.w || image_.h != r.h) {
        image_.release();
        image_.create2D(r.w, r.h, GL_RGBA8);
        image_.filter(GL_LINEAR, GL_LINEAR);
        image_.wrap(GL_CLAMP_TO_EDGE);
    }
    image_.bind(0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
}

// The dark side, for the whole world.
void WorldMap::updateNight(const dvec3& sunB) {
    if (nightTex_.id && glm::dot(sunB, nightSun_) > std::cos(0.1 / DEG)) return;
    nightSun_ = sunB;
    std::vector<uint8_t> px((size_t)NX * NY * 4);
    JobSystem::get().parallelFor(NY, [&](int y) {
        double la = (90.0 - (y + 0.5) * 180.0 / NY) / DEG, cl = std::cos(la), sl = std::sin(la);
        for (int x = 0; x < NX; x++) {
            double lo = ((x + 0.5) * 360.0 / NX - 180.0) / DEG, e = cl * (std::cos(lo) * sunB.x + std::sin(lo) * sunB.y) + sl * sunB.z;
            // Dusk, then darker and darker till the sun is some 18 degrees down.
            float a = (float)(0.55 * smoothstepd(0.03, -0.06, e) + 0.45 * smoothstepd(0.0, -0.31, e));
            uint8_t* p = &px[((size_t)y * NX + x) * 4];
            p[0] = 4, p[1] = 8, p[2] = 30, p[3] = (uint8_t)(a * 178.0f + 0.5f);
        }
    });
    if (!nightTex_.id) {
        nightTex_.create2D(NX, NY, GL_RGBA8);
        nightTex_.filter(GL_LINEAR, GL_LINEAR);
        nightTex_.wrap(GL_REPEAT);
    }
    nightTex_.bind(0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, NX, NY, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
}

// Clouds, rain and storms of the moment over the part of the world the map shows.
void WorldMap::updateWeather(const Context& c, const Body& b, const PlanetMacro& m, const Region& seen) {
    const bool rain = view == Weather;
    const int H = std::clamp((int)std::lround((double)WX * seen.h / seen.w), 16, WX);
    const bool moved = weather_.empty() || !(seen == weatherRegion_) || H != weatherH_;
    const double wall = ImGui::GetTime();
    if (!moved && rain == weatherRain_ && std::abs(c.simTime - weatherTime_) < 60.0) return;
    if (std::abs(wall - weatherAsked_) < (moved ? 0.1 : 0.25)) return;
    weatherAsked_ = wall;
    const double dx = seen.w * seen.degPerPx / WX, dy = seen.h * seen.degPerPx / H;
    std::vector<vec3> dirs((size_t)WX * H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < WX; x++) dirs[(size_t)y * WX + x] = vec3(dirAt(std::clamp(seen.lat1 - (y + 0.5) * dy, -89.9, 89.9), seen.lon0 + (x + 0.5) * dx));
    std::vector<vec4> w, h;
    if (!c.planets->probeWeather(b, dirs, w, &h, nullptr, true)) return;
    weather_ = std::move(w);
    high_ = std::move(h);
    weatherTime_ = c.simTime;
    weatherRain_ = rain;
    if (moved) {
        weatherTemp_.resize(dirs.size());
        weatherWet_.resize(dirs.size());
        JobSystem::get().parallelFor(H, [&](int y) {
            for (int x = 0; x < WX; x++) {
                size_t i = (size_t)y * WX + x;
                vec4 m0, m1, m2;
                m.sample(dvec3(dirs[i]), m0, m1, m2);
                weatherTemp_[i] = m1.x;
                weatherWet_[i] = m0.x < 0.0f;
            }
        });
    }
    weatherRegion_ = seen;
    weatherH_ = H;
    const weather::Season* se = c.planets->season(b.id);
    std::vector<uint8_t> px((size_t)WX * H * 4);
    for (int y = 0; y < H; y++) {
        double lat = seen.lat1 - (y + 0.5) * dy;
        vec4 s = se ? se->at(std::clamp(lat, -90.0, 90.0) / DEG) : vec4(0.0f);
        for (int x = 0; x < WX; x++) {
            size_t i = (size_t)y * WX + x;
            const vec4 &W = weather_[i], &Hi = high_[i];
            // One layer over the other: how much of the map still shows, and the colour so far.
            vec3 col(0.0f);
            float through = 1.0f;
            auto over = [&](vec3 k, float a) { col = glm::mix(col, k, a), through *= 1.0f - a; };
            over(vec3(0.85f, 0.88f, 0.92f), std::clamp(Hi.x * 0.25f + Hi.z * 0.35f, 0.0f, 0.5f));
            over(vec3(0.97f), std::clamp(W.x * 1.1f - 0.15f, 0.0f, 0.9f) * (rain ? 1.0f : 0.9f));
            if (rain && b.type != BodyType::Desert) {
                float temp = weatherTemp_[i] + (weatherWet_[i] ? s.y : s.x);
                over(temp < 0.0f ? vec3(0.65f, 0.60f, 0.90f) : vec3(0.15f, 0.40f, 0.85f), std::clamp(W.z * 1.3f, 0.0f, 0.85f));
                over(vec3(0.95f, 0.25f, 0.2f), std::clamp(W.w * 1.4f - 0.4f, 0.0f, 0.8f));
            } else if (rain) over(vec3(0.80f, 0.58f, 0.36f), std::clamp(W.z * 1.2f, 0.0f, 0.85f)); // (there it is dust)
            float a = std::abs(lat) > 90.0 ? 0.0f : 1.0f - through;
            if (a > 1e-3f) col /= a;
            for (int q = 0; q < 3; q++) px[i * 4 + q] = (uint8_t)(std::clamp(col[q], 0.0f, 1.0f) * 255.0f + 0.5f);
            px[i * 4 + 3] = (uint8_t)(a * 255.0f + 0.5f);
        }
    }
    if (weatherTex_.w != WX || weatherTex_.h != H) {
        weatherTex_.release();
        weatherTex_.create2D(WX, H, GL_RGBA8);
        weatherTex_.filter(GL_LINEAR, GL_LINEAR);
        weatherTex_.wrap(GL_CLAMP_TO_EDGE);
    }
    weatherTex_.bind(0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, WX, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
}

// The highest and the lowest ground: from the relief map of the weather, then up (or
// down) the slope on the ground itself.
void WorldMap::findExtremes(const PlanetMacro& m) {
    const int M = 90;
    std::vector<vec2> best(M, vec2(-1e9f, 1e9f));
    std::vector<dvec3> hi(M), lo(M);
    JobSystem::get().parallelFor(M, [&](int y) {
        for (int x = 0; x < 2 * M; x++) {
            dvec3 d = dirAt(90.0 - (y + 0.5) * 180.0 / M, (x + 0.5) * 360.0 / (2 * M));
            float h = (float)m.height(d, nullptr, 0.0f, m.kMacro + 3, false);
            if (h > best[y].x) best[y].x = h, hi[y] = d;
            if (h < best[y].y) best[y].y = h, lo[y] = d;
        }
    });
    int a = 0, b = 0;
    for (int y = 0; y < M; y++) {
        if (best[y].x > best[a].x) a = y;
        if (best[y].y < best[b].y) b = y;
    }
    auto climb = [&](dvec3 d, double sign) {
        double h = m.height(d, nullptr, 0.0f, 99, false) * sign;
        for (double st = 1.0; st > 0.002; st *= 0.72)
            for (int k = 0; k < 12; k++) {
                double la = latOf(d) + std::sin(k * TAU / 12) * st, lo2 = lonOf(d) + std::cos(k * TAU / 12) * st / std::max(std::cos(latOf(d) / DEG), 0.1);
                dvec3 n = dirAt(std::clamp(la, -90.0, 90.0), lo2);
                double v = m.height(n, nullptr, 0.0f, 99, false) * sign;
                if (v > h) h = v, d = n;
            }
        return std::pair<dvec3, float>(d, (float)(h * sign));
    };
    std::tie(highest_, highestM_) = climb(hi[a], 1.0);
    std::tie(lowest_, lowestM_) = climb(lo[b], -1.0);
}

static std::string km(double m) {
    char b[48];
    if (m >= 1e6) snprintf(b, sizeof b, "%.0f km", m / 1000.0);
    else if (m >= 1e4) snprintf(b, sizeof b, "%.0f km", m / 1000.0);
    else snprintf(b, sizeof b, "%.1f km", m / 1000.0);
    return b;
}
static std::string km2(double a) {
    char b[48];
    a /= 1e6;
    if (a >= 1e6) snprintf(b, sizeof b, "%.2f million km\xC2\xB2", a / 1e6);
    else if (a >= 1e4) snprintf(b, sizeof b, "%.0f 000 km\xC2\xB2", a / 1e3);
    else snprintf(b, sizeof b, "%.0f km\xC2\xB2", a);
    return b;
}
static std::string place(double lat, double lon) {
    lon = std::fmod(lon + 540.0, 360.0) - 180.0;
    if (lon < -180.0) lon += 360.0;
    char b[64];
    snprintf(b, sizeof b, "%.2f\xC2\xB0 %c  %.2f\xC2\xB0 %c", std::abs(lat), lat < 0 ? 'S' : 'N', std::abs(lon), lon < 0 ? 'W' : 'E');
    return b;
}

void WorldMap::legend(const Body& b, float width) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto col = [](vec3 c) { return IM_COL32((int)(c.x * 255), (int)(c.y * 255), (int)(c.z * 255), 255); };
    auto bar = [&](auto&& at, float lo, float hi, std::initializer_list<float> marks, const char* unit) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = std::min(width, 420.0f), h = 12.0f;
        for (int i = 0; i < (int)w; i++) dl->AddRectFilled(ImVec2(p.x + i, p.y), ImVec2(p.x + i + 1, p.y + h), col(at(lo + (hi - lo) * i / w)));
        for (float m : marks) {
            float x = p.x + (m - lo) / (hi - lo) * w;
            char t[32];
            snprintf(t, sizeof t, "%.0f", m);
            dl->AddLine(ImVec2(x, p.y + h), ImVec2(x, p.y + h + 3), IM_COL32(200, 200, 200, 255));
            dl->AddText(ImVec2(std::clamp(x - ImGui::CalcTextSize(t).x * 0.5f, p.x, p.x + w - ImGui::CalcTextSize(t).x), p.y + h + 3), IM_COL32(200, 200, 200, 255), t);
        }
        dl->AddText(ImVec2(p.x + w + 10, p.y - 1), IM_COL32(200, 200, 200, 255), unit);
        ImGui::Dummy(ImVec2(w + 60, h + 20));
    };
    auto key = [&](vec3 c, const char* t) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        float s = ImGui::GetTextLineHeight();
        dl->AddRectFilled(p, ImVec2(p.x + s, p.y + s), col(c));
        ImGui::Dummy(ImVec2(s, s));
        ImGui::SameLine();
        ImGui::TextUnformatted(t);
    };
    auto next = [&](const char* t) {
        ImGui::SameLine(0, 14);
        if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(t).x + 30) ImGui::NewLine();
    };
    switch (view) {
    case Elevation: {
        float lo = b.surf.liquid ? -std::max(-lowestM_, 100.0f) : lowestM_, hi = std::max(highestM_, 100.0f);
        bar([&](float m) { return b.surf.liquid ? (m < 0 ? gradient(SEA, m / -lo) : gradient(LAND, m / hi)) : gradient(LAND, (m - lo) / (hi - lo)); }, lo, hi, {lo, lo * 0.5f, 0.0f, hi * 0.5f, hi}, "m");
        break;
    }
    case Temperature: bar([](float t) { return gradient(HEAT, t); }, -50, 45, {-50, -25, 0, 25, 45}, now_ ? "\xC2\xB0""C now" : "\xC2\xB0""C over the year"); break;
    case Moisture: bar([](float t) { return gradient(WET, t / 100.0f); }, 0, 100, {0, 25, 50, 75, 100}, "% (climate moisture)"); break;
    case Climate:
        for (size_t i = 0; i < std::size(ZONES); i++) {
            if (i) next(ZONES[i].name);
            key(ZONES[i].c, ZONES[i].name);
        }
        break;
    case Plates:
        key(vec3(0.80f, 0.12f, 0.10f), "plates collide (mountains, trenches)");
        next("plates part (rifts, ridges)");
        key(vec3(0.10f, 0.35f, 0.85f), "plates part (rifts, ridges)");
        break;
    case Weather:
        key(vec3(0.97f), "clouds");
        next("rain");
        key(vec3(0.15f, 0.40f, 0.85f), "rain");
        next("snow");
        key(vec3(0.65f, 0.60f, 0.90f), "snow");
        next("thunderstorms");
        key(vec3(0.95f, 0.25f, 0.2f), "thunderstorms");
        break;
    case Basins: ImGui::TextDisabled("Each colour is the land that drains to one mouth; the small basins along the coasts are grey."); break;
    default: break;
    }
}

WorldMap::Travel WorldMap::draw(const Context& c) {
    Travel go;
    if (!visible) return go;
    const Body& b = c.sys->bodies[c.body];
    if (body_ != b.id) { // another world
        body_ = b.id;
        look(0.0, 0.0, 1.0);
        job_.reset();
        shown_.reset();
        shownSerial_ = -1;
        weather_.clear();
        weatherTime_ = weatherAsked_ = -1e30;
        nightSun_ = lastSun_ = dvec3(0.0);
        pickRiver_ = pickBasin_ = pickLake_ = -1;
        highestM_ = lowestM_ = 0;
    }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(std::min(vp->Size.x * 0.92f, 1480.0f), std::min(vp->Size.y * 0.9f, 860.0f)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(620, 380), ImVec2(1e5f, 1e5f));
    ImGui::SetNextWindowBgAlpha(1.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.28f, 0.30f, 0.34f, 1.0f)); // (unticked boxes should show)
    struct Pop {
        ~Pop() { ImGui::PopStyleColor(); }
    } pop;
    char title[160];
    snprintf(title, sizeof title, "Map of %s###worldmap", b.name.c_str());
    if (!ImGui::Begin(title, &visible, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return go;
    }
    // (Keeps its maps, or has them made: this world matters now.)
    c.planets->wantsBody(b, 1e9);
    std::shared_ptr<PlanetMacro> m = c.planets->macroShared(b.id);
    if (!m) {
        ImGui::TextUnformatted("Surveying this world...");
        ImGui::End();
        return go;
    }
    const Geography& geo = m->geo;
    const bool dry = !b.surf.liquid; // (its rivers left nothing but their beds)
    if (highestM_ == 0 && lowestM_ == 0) findExtremes(*m);

    // ---- Views
    auto has = [&](int v) {
        switch (v) {
        case Basins: case Rivers: return !geo.basins.empty();
        case Moisture: case Climate: return b.type == BodyType::Terrestrial || b.type == BodyType::Ocean;
        case Plates: return geo.plates > 0;
        case Weather: return b.atm.clouds && !b.atm.opaqueDeck;
        default: return true;
        }
    };
    if (!has(view)) view = Physical;
    for (int v = 0; v < VIEWS; v++) {
        if (!has(v)) continue;
        if (v) ImGui::SameLine();
        if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(viewName(v)).x + 24) ImGui::NewLine();
        if (ImGui::RadioButton(viewName(v), view == v)) view = v;
    }
    ImGui::Checkbox("Grid", &grid_);
    if (!geo.rivers.empty()) {
        ImGui::SameLine();
        ImGui::Checkbox("Rivers", &rivers_);
        ImGui::SameLine();
        ImGui::Checkbox("Names", &names_);
    }
    ImGui::SameLine();
    ImGui::Checkbox("Day and night", &night_);
    if (view == Physical && has(Weather)) {
        ImGui::SameLine();
        ImGui::Checkbox("Clouds", &clouds_);
    }
    if (view == Elevation) {
        ImGui::SameLine();
        if (ImGui::Checkbox("Contours", &contours_)) colouredView_ = -1;
    }
    if (view == Temperature || view == Physical) {
        ImGui::SameLine();
        ImGui::Checkbox("As it is now", &now_);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nUnticked: the mean of the year", view == Temperature ? "By the season and the time of day" : "Snow, ice and plants by the season");
    }
    ImGui::SameLine();
    if (ImGui::Button("Whole world")) look(0.0, lon_, 1.0);
    ImGui::SameLine();
    if (ImGui::Button("Where I am")) look(latOf(c.camera), lonOf(c.camera), std::max(zoom_, 6.0));

    // ---- The map
    const float side = std::clamp(ImGui::GetContentRegionAvail().x * 0.26f, 230.0f, 340.0f), below = 44.0f;
    ImVec2 at = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    ImVec2 size(std::floor(std::max(avail.x - side - 10.0f, 200.0f)), std::floor(std::max(avail.y - below, 120.0f)));
    // Twice as wide as high, at whole-world zoom.
    double degPerPx = std::max(360.0 / size.x, 180.0 / size.y) / zoom_;
    ImGui::InvisibleButton("##map", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    bool hovered = ImGui::IsItemHovered();
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
        lon_ -= io.MouseDelta.x * degPerPx;
        lat_ += io.MouseDelta.y * degPerPx;
    }
    if (hovered && io.MouseWheel != 0.0f) {
        // (What is under the cursor stays there.)
        double mx = io.MousePos.x - at.x - size.x * 0.5, my = io.MousePos.y - at.y - size.y * 0.5, old = degPerPx;
        zoom_ = std::clamp(zoom_ * std::pow(1.25, (double)io.MouseWheel), 1.0, 180.0);
        degPerPx = std::max(360.0 / size.x, 180.0 / size.y) / zoom_;
        lon_ += mx * (old - degPerPx);
        lat_ -= my * (old - degPerPx);
    }
    double halfLat = size.y * 0.5 * degPerPx;
    lat_ = halfLat >= 90.0 ? 0.0 : std::clamp(lat_, -90.0 + halfLat, 90.0 - halfLat);
    if (lon_ > 180.0 || lon_ < -180.0) lon_ = std::fmod(lon_ + 540.0, 360.0) - 180.0;
    const double left = lon_ - size.x * 0.5 * degPerPx, upper = lat_ + halfLat;

    if (job_ && job_->done) {
        shown_ = job_;
        shownSerial_ = job_->serial;
        job_.reset();
    }
    Region want{left, upper, degPerPx, (int)size.x, (int)size.y};
    if (!job_ && (!shown_ || !(want == wanted_)) && !(shown_ && ImGui::IsMouseDown(ImGuiMouseButton_Left) && hovered && io.MouseDelta.x * io.MouseDelta.x + io.MouseDelta.y * io.MouseDelta.y > 0)) request(want, m);
    // ---- What time does to it
    dvec3 sunB(1, 0, 0);
    c.sys->irradiance(b.pos, &sunB);
    sunB = glm::normalize(glm::inverse(b.orientation(c.simTime)) * sunB);
    // (Where days go by in a few frames, night and day would only flicker: they fade out.)
    double turned = glm::length(lastSun_) > 0.5 ? std::acos(std::clamp(glm::dot(lastSun_, sunB), -1.0, 1.0)) / TAU : 0.0;
    nightRush_ += (turned - nightRush_) * 0.2;
    lastSun_ = sunB;
    const float dayShown = (float)smoothstepd(0.10, 0.03, nightRush_);
    if (night_ && dayShown > 0.0f) updateNight(sunB);
    const bool clouds = has(Weather) && (view == Weather || (view == Physical && clouds_));
    if (clouds) updateWeather(c, b, *m, want);
    if (shown_) {
        bool stale = colouredSerial_ != shownSerial_ || colouredView_ != view * 1000 + pickBasin_ + 1 || colouredNow_ != now_;
        if (!stale && now_ && (view == Physical || view == Temperature || view == Weather) && ImGui::GetTime() - colouredAt_ > 0.12) {
            // Afternoons move on with the sun, snow and ice with the season.
            if (view == Temperature && dayShown > 0.0f && glm::dot(colouredSun_, sunB) < std::cos(1.0 / DEG)) stale = true;
            const weather::Season* se = c.planets->season(b.id);
            if (se && colouredSeason_.size() == (size_t)weather::SEASON_N)
                for (int k = 0; k < weather::SEASON_N && !stale; k++) stale = glm::length(vec3(se->t[k] - colouredSeason_[k])) > 0.25f;
        }
        if (stale) {
            colour(c, b, sunB);
            colouredSerial_ = shownSerial_;
            colouredView_ = view * 1000 + pickBasin_ + 1;
            colouredNow_ = now_;
            colouredSun_ = sunB;
            colouredAt_ = ImGui::GetTime();
            colouredSeason_.clear();
            if (const weather::Season* se = c.planets->season(b.id)) colouredSeason_.assign(se->t, se->t + weather::SEASON_N);
        }
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 end(at.x + size.x, at.y + size.y);
    dl->PushClipRect(at, end, true);
    dl->AddRectFilled(at, end, IM_COL32(24, 24, 24, 255));
    auto px = [&](double lat, double lon) { return ImVec2((float)(at.x + (lon - left) / degPerPx), (float)(at.y + (upper - lat) / degPerPx)); };
    // Longitude of a place, on the turn of the world nearest to the middle of the map.
    auto near = [&](double lon) { return lon + 360.0 * std::round((lon_ - lon) / 360.0); };
    if (shown_ && image_.id) {
        const Region& r = shown_->region;
        for (int k = -1; k <= 1; k++) // (while the next picture is made, the last one moves along)
            dl->AddImage((ImTextureID)(intptr_t)image_.id, px(r.lat1, r.lon0 + k * 360.0), px(r.lat1 - r.h * r.degPerPx, r.lon0 + r.w * r.degPerPx + k * 360.0));
    }
    const double metresPerPx = degPerPx / DEG * b.radius;
    if (clouds && weatherTex_.id && !weather_.empty()) {
        const Region& r = weatherRegion_;
        const double wide = r.w * r.degPerPx;
        const float once = (float)std::min(360.0 / wide, 1.0); // (see-through, so no part may be drawn twice)
        for (int k = -1; k <= 1; k++) {
            float u0 = k == 1 ? 1.0f - once : 0.0f, u1 = k == -1 ? once : 1.0f;
            if (wide < 360.0) u0 = 0.0f, u1 = 1.0f;
            dl->AddImage((ImTextureID)(intptr_t)weatherTex_.id, px(r.lat1, r.lon0 + k * 360.0 + u0 * wide), px(r.lat1 - r.h * r.degPerPx, r.lon0 + k * 360.0 + u1 * wide), ImVec2(u0, 0), ImVec2(u1, 1));
        }
    }
    // ---- Rivers
    if (rivers_ && !m->rivers.empty() && view != Weather) {
        const bool main = view == Rivers;
        const float least = (float)std::clamp(metresPerPx / (main ? 900.0 : 420.0), 0.0, main ? 45.0 : 90.0);
        const ImU32 blue = view == Temperature || view == Moisture || view == Climate || view == Plates ? IM_COL32(30, 60, 110, 170) : IM_COL32(28, 88, 160, 230);
        for (const RiverSeg& s : m->rivers) {
            if (s.kind == RIVER_KARST || std::max(s.w0, s.w1) < least) continue;
            double lon0 = near(lonOf(s.p0)), lat0 = latOf(s.p0);
            if (lon0 < left - 3 || lon0 > left + size.x * degPerPx + 3 || lat0 > upper + 3 || lat0 < upper - size.y * degPerPx - 3) continue;
            ImVec2 pts[5];
            int n = metresPerPx > 6000 ? 1 : 4;
            for (int k = 0; k <= n; k++) {
                dvec3 d = s.course((double)k / n);
                double lo = lonOf(d);
                pts[k] = px(latOf(d), lon0 + std::remainder(lo - lon0, 360.0));
            }
            float w = std::clamp((float)(std::sqrt(std::max(s.w0, s.w1)) * (main ? 0.17 : 0.12) * std::pow(zoom_, 0.22)), 0.7f, 6.0f);
            dl->AddPolyline(pts, n + 1, dry ? IM_COL32(235, 200, 140, 170) : s.kind == RIVER_DRY ? IM_COL32(150, 120, 70, 160) : blue, 0, w);
        }
    }
    auto stem = [&](const Geography::River& r, ImU32 col, float w) {
        std::vector<ImVec2> line;
        double lo = near(lonOf(r.path.back()));
        for (size_t k = r.path.size(); k-- > 0;) {
            lo += std::remainder(lonOf(r.path[k]) - lo, 360.0);
            line.push_back(px(latOf(r.path[k]), lo));
        }
        dl->AddPolyline(line.data(), (int)line.size(), col, 0, w);
    };
    if (view == Rivers)
        for (int k = std::min<int>((int)geo.rivers.size(), 20) - 1; k >= 0; k--) {
            vec3 q = numbered(k, 0.75f, 0.62f);
            stem(geo.rivers[k], IM_COL32((int)(q.x * 255), (int)(q.y * 255), (int)(q.z * 255), 235), 3.0f);
        }
    if (pickRiver_ >= 0 && pickRiver_ < (int)geo.rivers.size()) {
        stem(geo.rivers[pickRiver_], IM_COL32(0, 0, 0, 160), 6.0f);
        stem(geo.rivers[pickRiver_], IM_COL32(255, 200, 40, 255), 3.5f);
    }
    // ---- Night, the line between it and the day, and where the sun stands overhead
    if (night_ && dayShown > 0.0f && nightTex_.id) {
        // (Views that tell something by their colours are darkened less.)
        const float dark = dayShown * (view == Physical ? 1.0f : view == Weather ? 0.9f : 0.5f);
        for (int k = -1; k <= 1; k++) {
            double lo = lon_ - std::fmod(lon_ + 540.0, 360.0) + k * 360.0;
            dl->AddImage((ImTextureID)(intptr_t)nightTex_.id, px(90.0, lo), px(-90.0, lo + 360.0), ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(dark * 255.0f)));
        }
        dvec3 u = glm::normalize(glm::cross(std::abs(sunB.z) < 0.99 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), sunB)), v = glm::cross(sunB, u);
        const ImU32 line = IM_COL32(255, 214, 120, (int)(150 * dayShown));
        ImVec2 last;
        for (int k = 0; k <= 360; k++) {
            double a = k / DEG;
            dvec3 d = u * std::cos(a) + v * std::sin(a);
            ImVec2 p = px(latOf(d), near(lonOf(d)));
            if (k && std::abs(p.x - last.x) < 90.0 / degPerPx) dl->AddLine(last, p, line, 1.3f);
            last = p;
        }
        ImVec2 p = px(latOf(sunB), near(lonOf(sunB)));
        const ImU32 gold = IM_COL32(255, 205, 70, (int)(255 * dayShown));
        for (int k = 0; k < 8; k++) {
            float ca = std::cos(k * (float)TAU / 8), sa = std::sin(k * (float)TAU / 8);
            dl->AddLine(ImVec2(p.x + ca * 9, p.y + sa * 9), ImVec2(p.x + ca * 13, p.y + sa * 13), gold, 1.6f);
        }
        dl->AddCircleFilled(p, 6.0f, gold);
        dl->AddCircle(p, 6.0f, IM_COL32(60, 40, 0, (int)(200 * dayShown)), 0, 1.0f);
    }
    // ---- Grid
    auto text = [&](ImVec2 p, ImU32 col, const char* t, bool mid = false) {
        if (mid) p.x -= ImGui::CalcTextSize(t).x * 0.5f;
        for (int k = 0; k < 4; k++) dl->AddText(ImVec2(p.x + (k & 1 ? 1 : -1), p.y + (k & 2 ? 1 : -1)), IM_COL32(0, 0, 0, 150), t);
        dl->AddText(p, col, t);
    };
    if (grid_) {
        double width = size.x * degPerPx, st = width > 200 ? 30 : width > 90 ? 15 : width > 40 ? 10 : width > 16 ? 5 : width > 6 ? 2 : width > 2.5 ? 1 : 0.5;
        for (double lo = std::ceil(left / st) * st; lo < left + width; lo += st) {
            dl->AddLine(px(std::min(upper, 90.0), lo), px(std::max(upper - size.y * degPerPx, -90.0), lo), IM_COL32(0, 0, 0, 45));
            double l = std::remainder(lo, 360.0);
            char t[24];
            snprintf(t, sizeof t, "%g\xC2\xB0%s", std::abs(l), l == 0 || std::abs(l) == 180 ? "" : l < 0 ? "W" : "E");
            text(ImVec2(px(0, lo).x + 3, std::min(px(-90.0, 0).y, end.y) - 17), IM_COL32(235, 235, 235, 200), t);
        }
        for (double la = std::ceil((upper - size.y * degPerPx) / st) * st; la <= std::min(upper, 90.0); la += st) {
            if (la < -90.0) continue;
            dl->AddLine(px(la, left), px(la, left + width), la == 0 ? IM_COL32(120, 20, 20, 110) : IM_COL32(0, 0, 0, 45));
            char t[24];
            snprintf(t, sizeof t, "%g\xC2\xB0%s", std::abs(la), la == 0 ? "" : la < 0 ? "S" : "N");
            text(ImVec2(at.x + 4, px(la, 0).y + (la == -90.0 ? -34 : 1)), IM_COL32(235, 235, 235, 200), t);
        }
    }
    // ---- Wind, in the weather view
    if (view == Weather) {
        for (float y = at.y + 22; y < end.y; y += 44)
            for (float x = at.x + 22; x < end.x; x += 44) {
                double la = upper - (y - at.y) * degPerPx, lo = left + (x - at.x) * degPerPx;
                if (std::abs(la) > 87) continue;
                dvec3 d = dirAt(la, lo), w = weather::wind(b, d, c.simTime, 0.4), e = glm::normalize(glm::cross(dvec3(0, 0, 1), d)), n = glm::cross(d, e);
                float wx = (float)glm::dot(w, e), wy = (float)-glm::dot(w, n), sp = std::hypot(wx, wy);
                if (sp < 0.5f) continue;
                float len = std::clamp(sp * 1.6f, 4.0f, 30.0f);
                ImVec2 v(wx / sp, wy / sp), tip(x + v.x * len * 0.5f, y + v.y * len * 0.5f), tail(x - v.x * len * 0.5f, y - v.y * len * 0.5f);
                ImU32 col = sp > 20 ? IM_COL32(200, 40, 30, 230) : IM_COL32(20, 20, 40, 170);
                dl->AddLine(tail, tip, col, 1.4f);
                dl->AddLine(tip, ImVec2(tip.x - v.x * 5 + v.y * 3, tip.y - v.y * 5 - v.x * 3), col, 1.4f);
                dl->AddLine(tip, ImVec2(tip.x - v.x * 5 - v.y * 3, tip.y - v.y * 5 + v.x * 3), col, 1.4f);
            }
    }
    // ---- Names, as many as there is room for
    if (names_ && view != Weather) {
        std::vector<ImVec4> taken;
        auto label = [&](const dvec3& d, const char* t, ImU32 col) {
            ImVec2 p = px(latOf(d), near(lonOf(d))), s = ImGui::CalcTextSize(t);
            ImVec4 q(p.x - s.x * 0.5f - 4, p.y - 2, p.x + s.x * 0.5f + 4, p.y + s.y + 2);
            if (q.x < at.x || q.z > end.x || q.y < at.y || q.w > end.y) return;
            for (const ImVec4& o : taken)
                if (q.x < o.z && q.z > o.x && q.y < o.w && q.w > o.y) return;
            taken.push_back(q);
            text(p, col, t, true);
        };
        const size_t room = (size_t)std::clamp(8.0 * std::sqrt(zoom_) * zoom_, 10.0, 150.0);
        if (view == Basins)
            for (size_t k = 0; k < std::min(geo.basins.size(), std::min<size_t>(room, 60)); k++)
                if (geo.basins[k].river >= 0) {
                    const auto& path = geo.rivers[geo.basins[k].river].path;
                    label(path[path.size() / 2], geo.basins[k].name.c_str(), IM_COL32(255, 255, 255, 255));
                }
        if (rivers_ && view != Basins)
            for (size_t k = 0; k < std::min(geo.rivers.size(), room); k++) label(geo.rivers[k].path[geo.rivers[k].path.size() * 3 / 5], geo.rivers[k].name.c_str(), IM_COL32(200, 228, 255, 255));
        for (size_t k = 0; k < std::min(geo.lakes.size(), room / 2); k++) label(geo.lakes[k].at, ("Lake " + geo.lakes[k].name).c_str(), IM_COL32(180, 240, 250, 255));
        if (view == Physical || view == Elevation) {
            char t[64];
            snprintf(t, sizeof t, "\xE2\x96\xB2 %.0f m", highestM_);
            label(highest_, highestM_ > 0 ? t + 4 : t, IM_COL32(255, 235, 200, 255));
        }
    }
    // ---- Us, unless we are off at another world
    if (double off = glm::length(c.camera) / b.radius; off < 100.0) {
        ImVec2 p = px(latOf(c.camera), near(lonOf(c.camera)));
        dvec3 u = glm::normalize(c.camera), e = glm::normalize(glm::cross(dvec3(0, 0, 1), u) + dvec3(1e-9, 0, 0)), n = glm::cross(u, e);
        float hx = (float)glm::dot(c.heading, e), hy = (float)-glm::dot(c.heading, n), l = std::hypot(hx, hy);
        if (l > 0.05f && off < 3.0) {
            ImVec2 v(hx / l, hy / l);
            dl->AddTriangleFilled(ImVec2(p.x + v.x * 17, p.y + v.y * 17), ImVec2(p.x + v.y * 6, p.y - v.x * 6), ImVec2(p.x - v.y * 6, p.y + v.x * 6), IM_COL32(255, 70, 40, 230));
        }
        dl->AddCircleFilled(p, 5.0f, IM_COL32(255, 255, 255, 255));
        dl->AddCircleFilled(p, 3.6f, IM_COL32(230, 40, 20, 255));
    }
    if (pickLake_ >= 0 && pickLake_ < (int)geo.lakes.size()) dl->AddCircle(px(latOf(geo.lakes[pickLake_].at), near(lonOf(geo.lakes[pickLake_].at))), 16.0f, IM_COL32(255, 200, 40, 255), 0, 2.5f);
    // Scale
    {
        double wantM = metresPerPx * 130.0, base = std::pow(10.0, std::floor(std::log10(wantM))), len = wantM / base >= 5 ? base * 5 : wantM / base >= 2 ? base * 2 : base;
        float w = (float)(len / metresPerPx);
        ImVec2 p(end.x - w - 34, std::min(px(-90.0, 0).y, end.y) - 36);
        dl->AddLine(p, ImVec2(p.x + w, p.y), IM_COL32(255, 255, 255, 230), 2.0f);
        text(ImVec2(p.x + w * 0.5f, p.y - 17), IM_COL32(255, 255, 255, 230), (km(len) + (zoom_ < 4 ? " at the equator" : "")).c_str(), true);
    }
    dl->PopClipRect();
    if (!shown_) dl->AddText(ImVec2(at.x + size.x * 0.5f - 50, at.y + size.y * 0.5f), IM_COL32(220, 220, 220, 255), "Drawing the map...");

    // ---- What is under the cursor
    if (hovered && shown_) {
        double la = upper - (io.MousePos.y - at.y) * degPerPx, lo = left + (io.MousePos.x - at.x) * degPerPx;
        const Region& r = shown_->region;
        int gx = (int)((lo - r.lon0) / r.degPerPx), gy = (int)((r.lat1 - la) / r.degPerPx);
        if (std::abs(la) <= 90.0 && gx >= 0 && gy >= 0 && gx < r.w && gy < r.h) {
            const Ground& g = shown_->ground[(size_t)gy * r.w + gx];
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(place(la, lo).c_str());
            if (g.h < g.water) ImGui::Text("%s %.0f m deep%s", g.water > 1.0f ? "Lake," : "Sea,", g.water - g.h, g.water > 1.0f ? (", " + std::to_string((int)g.water) + " m above the sea").c_str() : "");
            else ImGui::Text("%.0f m", g.h);
            ImGui::Text("%.1f \xC2\xB0""C over the year", g.temp);
            {
                dvec3 d = dirAt(la, lo);
                ImGui::Text("%.1f \xC2\xB0""C now", g.temp + warmth(b, g, d, la, c.planets->season(b.id), lagging(b, sunB), PlanetRenderer::daySwing(b)));
                // The sun's own time there: twelve when it stands highest.
                double hour = std::fmod(36.0 + std::remainder(lo - lonOf(sunB), 360.0) / 15.0 * (b.rotPeriod >= 0 ? 1.0 : -1.0), 24.0), up = std::asin(std::clamp(glm::dot(d, sunB), -1.0, 1.0)) * DEG;
                ImGui::Text("Local time %02d:%02d, sun %.0f\xC2\xB0 %s", (int)hour, (int)(hour * 60.0) % 60, std::abs(up), up > 0 ? "up" : "below the horizon");
                if (clouds && !weather_.empty()) {
                    const Region& q = weatherRegion_;
                    int x = (int)((lo - q.lon0) / (q.w * q.degPerPx) * WX), y = (int)((q.lat1 - la) / (q.h * q.degPerPx) * weatherH_);
                    if (x >= 0 && y >= 0 && x < WX && y < weatherH_) {
                        vec4 W = weather_[(size_t)y * WX + x];
                        const char* fall = b.type == BodyType::Desert ? (W.z > 0.35f ? ", dust in the air" : "") : W.z < 0.08f ? "" : W.w > 0.5f ? ", thunderstorms" : W.z < 0.3f ? ", light showers" : ", rain or snow";
                        ImGui::Text("Clouds %.0f%%%s", std::clamp(W.x, 0.0f, 1.0f) * 100.0f, fall);
                    }
                }
            }
            if (has(Climate) && g.h >= g.water) ImGui::Text("%s, moisture %.0f%%", ZONES[zoneOf(g.temp, g.moist)].name, g.moist * 100.0f);
            if (g.basin >= 0 && g.basin < (int)geo.basins.size()) {
                const auto& bs = geo.basins[g.basin];
                if (!bs.name.empty()) ImGui::Text("Basin of the %s: %s%s", bs.name.c_str(), km2(bs.area).c_str(), bs.inland && !dry ? ", never reaches the sea" : "");
                else ImGui::Text("Small basin: %s", km2(bs.area).c_str());
            }
            // The nearest of the long rivers.
            int close = -1;
            double most = 7.0 * degPerPx / DEG;
            dvec3 d = dirAt(la, lo);
            for (size_t k = 0; k < geo.rivers.size(); k++)
                for (size_t q = 1; q < geo.rivers[k].path.size(); q++) {
                    dvec3 p0 = geo.rivers[k].path[q - 1], v = geo.rivers[k].path[q] - p0;
                    double t = std::clamp(glm::dot(d - p0, v) / std::max(glm::dot(v, v), 1e-30), 0.0, 1.0), off = glm::length(d - p0 - v * t);
                    if (off < most) most = off, close = (int)k;
                }
            if (close >= 0) ImGui::Text(dry ? "Dry river %s, %s long" : "River %s, %s long", geo.rivers[close].name.c_str(), km(geo.rivers[close].length).c_str());
            if (view == Plates) ImGui::Text("Plate %d of %d%s", g.plate + 1, geo.plates, g.edge > 25 ? ", colliding here" : g.edge < -25 ? ", parting here" : "");
            ImGui::TextDisabled("Double click to go there");
            ImGui::EndTooltip();
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) go = {true, la, std::remainder(lo, 360.0)};
            else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x == 0.0f) {
                if (view == Basins) pickBasin_ = pickBasin_ == g.basin ? -1 : g.basin;
                pickRiver_ = close;
            }
        }
    }

    // ---- Beside it: facts and lists
    ImGui::SetCursorScreenPos(ImVec2(end.x + 10, at.y));
    ImGui::BeginChild("##facts", ImVec2(0, size.y));
    auto show = [&](const dvec3& d, double zoom) { look(latOf(d), lonOf(d), std::max(zoom_, zoom)); };
    if (ImGui::BeginTabBar("##lists")) {
        if (ImGui::BeginTabItem("World")) {
            ImGui::Text("Radius %s", km(b.radius).c_str());
            ImGui::Text("Circumference %s", km(TAU * b.radius).c_str());
            if (dry) ImGui::Text("Surface %s, no open water", km2(2.0 * TAU * b.radius * b.radius).c_str());
            else if (geo.landShare > 0) {
                ImGui::Text("Land %.0f%% (%s)", geo.landShare * 100.0, km2(geo.landArea).c_str());
                ImGui::Text("Sea %.0f%%", (1.0 - geo.landShare) * 100.0);
            }
            if (const weather::Season* se = c.planets->season(b.id)) ImGui::Text("Axis tilted by %.1f\xC2\xB0", se->tilt * DEG);
            ImGui::Separator();
            ImGui::TextUnformatted(c.clock.c_str());
            if (const weather::Season* se = c.planets->season(b.id); se && se->tilt > 0.03) {
                static const char* names[4] = {"spring", "summer", "autumn", "winter"};
                double ph = std::fmod(se->phase * 4.0 + 4.0, 4.0), part = ph - std::floor(ph);
                const char* when = part < 0.33 ? "Early" : part > 0.67 ? "Late" : "Mid";
                ImGui::Text("%s %s in the north, %s in the south", when, names[(int)ph % 4], names[((int)ph + 2) % 4]);
            }
            ImGui::Text("Sun overhead at %s", place(latOf(sunB), lonOf(sunB)).c_str());
            ImGui::Separator();
            char t[96];
            snprintf(t, sizeof t, "Highest: %.0f m##hi", highestM_);
            if (ImGui::Selectable(t)) show(highest_, 8.0);
            snprintf(t, sizeof t, b.surf.liquid ? "Deepest: %.0f m##lo" : "Lowest: %.0f m##lo", lowestM_);
            if (ImGui::Selectable(t)) show(lowest_, 8.0);
            if (!geo.rivers.empty()) {
                ImGui::Separator();
                ImGui::TextWrapped(dry ? "Longest dry river: %s, %s" : "Longest river: %s, %s", geo.rivers[0].name.c_str(), km(geo.rivers[0].length).c_str());
                ImGui::TextWrapped("Largest basin: %s, %s", geo.basins[0].name.c_str(), km2(geo.basins[0].area).c_str());
                double inland = 0;
                for (const auto& q : geo.basins)
                    if (q.inland) inland += q.area;
                if (inland > 0 && !dry) ImGui::TextWrapped("%.1f%% of the land drains to places inland, not to the sea", 100.0 * inland / std::max(geo.landArea, 1.0));
            }
            if (!geo.lakes.empty()) ImGui::TextWrapped("Largest lake: %s, %s", geo.lakes[0].name.c_str(), km2(geo.lakes[0].area).c_str());
            if (geo.plates) ImGui::Text("Tectonic plates: %d", geo.plates);
            ImGui::EndTabItem();
        }
        if (!geo.rivers.empty() && ImGui::BeginTabItem(dry ? "Dry rivers" : "Rivers")) {
            for (size_t k = 0; k < std::min<size_t>(geo.rivers.size(), 60); k++) {
                const auto& r = geo.rivers[k];
                char t[160];
                snprintf(t, sizeof t, "%zu. %s   %s##r%zu", k + 1, r.name.c_str(), km(r.length).c_str(), k);
                if (ImGui::Selectable(t, pickRiver_ == (int)k)) {
                    pickRiver_ = pickRiver_ == (int)k ? -1 : (int)k;
                    if (pickRiver_ >= 0) show(r.path[r.path.size() / 2], std::clamp(8.0e6 / std::max(r.length, 1.0), 2.0, 12.0));
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Drains %s, %.0f m wide at the end\n%s", km2(r.area).c_str(), r.width,
                                      dry ? "Ran dry long ago" : r.into == 0 ? "Flows into the sea" : r.into == 1 ? "Flows into a lake" : r.into == 2 ? "Joins another river" : "Never reaches the sea");
            }
            ImGui::EndTabItem();
        }
        if (!geo.basins.empty() && ImGui::BeginTabItem("Basins")) {
            for (size_t k = 0; k < std::min<size_t>(geo.basins.size(), 60); k++) {
                const auto& q = geo.basins[k];
                char t[160];
                snprintf(t, sizeof t, "%zu. %s   %s##b%zu", k + 1, q.name.c_str(), km2(q.area).c_str(), k);
                if (ImGui::Selectable(t, pickBasin_ == (int)k)) {
                    pickBasin_ = pickBasin_ == (int)k ? -1 : (int)k;
                    if (pickBasin_ >= 0) {
                        view = Basins;
                        show(q.river >= 0 ? geo.rivers[q.river].path[geo.rivers[q.river].path.size() / 2] : q.outlet, 2.0);
                    }
                }
                if (q.inland && !dry && ImGui::IsItemHovered()) ImGui::SetTooltip("Never reaches the sea");
            }
            ImGui::EndTabItem();
        }
        if (!geo.lakes.empty() && ImGui::BeginTabItem("Lakes")) {
            for (size_t k = 0; k < std::min<size_t>(geo.lakes.size(), 60); k++) {
                const auto& q = geo.lakes[k];
                char t[160];
                snprintf(t, sizeof t, "%zu. %s   %s##l%zu", k + 1, q.name.c_str(), km2(q.area).c_str(), k);
                if (ImGui::Selectable(t, pickLake_ == (int)k)) {
                    pickLake_ = pickLake_ == (int)k ? -1 : (int)k;
                    if (pickLake_ >= 0) show(q.at, 10.0);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%.0f m above the sea%s", q.level, q.salt ? ", salt, without outlet" : "");
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
    ImGui::SetCursorScreenPos(ImVec2(at.x, end.y + 6));
    ImGui::Dummy(ImVec2(1, 1)); // (some views have no legend)
    ImGui::SetCursorScreenPos(ImVec2(at.x, end.y + 6));
    legend(b, size.x * 0.7f);
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::End();
    return go;
}
