// Rocky planet surfaces (quadtree LOD terrain generated on the GPU), weather
// clouds and atmospheres for all bodies.
#pragma once

#include "render/renderer.h"
#include "system/system.h"
#include "planet/macro.h"
#include "planet/weather.h"
#include <unordered_map>
#include <memory>
#include <atomic>
#include <algorithm>

struct TerrainNode {
    int face = 0, level = 0, x = 0, y = 0;
    double a0 = 0, b0 = 0, size = 2;
    dvec3 dir0{0};
    double angRadius = 1;     // angular radius of the chunk footprint
    float hCenter = 0;        // terrain height near the centre (m)
    float hRange = 1e4f;      // conservative half range of heights in the chunk
    int layer = -1;
    uint32_t lastUsed = 0, lastVisited = 0;
    uint32_t splitFrame = 0;  // last frame the view drew its children instead
    TerrainNode* parent = nullptr;
    std::unique_ptr<TerrainNode> child[4];
};

struct MacroJob {
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    std::shared_ptr<PlanetMacro> result;
};

struct PlanetGpu {
    uint64_t id = 0;
    std::shared_ptr<MacroJob> job;
    std::shared_ptr<PlanetMacro> macro;
    bool uploaded = false;
    Texture macro0, macro1, macro2;
    std::unique_ptr<TerrainNode> roots[6];
    Texture lut;
    Texture elevCube;         // ground level for the cloud base (PlanetMacro::elevCube)
    Texture reliefCube, seaCube; // what the wind meets (PlanetMacro::reliefCube, seaCube)
    bool lutReady = false;
    // Weather maps for three moments: the last one, the next one, and the one after
    // that being built face by face. What is shown lies between the first two.
    Texture clouds[3];
    Texture high[3];          // the clouds above (cirrus and the like)
    dvec3 cloudOffset{0.0};   // accumulated wind drift of the cloud detail (body frame, wrapped)
    dvec3 evo[4]{};           // drift of the patterns of a cloud against each other (cloud_shape.glsl)
    dvec3 highWind[2]{};      // the same for the middle and high clouds, in the winds of their heights ...
    dvec3 highEvo[3]{};       // ... and how they form and dissolve (high_clouds.glsl)
    dvec3 churn{0.0};         // and dust
    dvec3 lastDrift{0.0};     // of the clouds since the frame before (m)
    double offsetTime = -1.0;
    dvec3 sunB{1, 0, 0};      // direction of the sun (body frame)
    uint32_t liveFrame = 0;   // the last frame its season and weather went on
    weather::Season season;
    double seasonTime = -1e30;
    int cloudFront = 0, cloudNext = 1, cloudBack = 2;
    bool nextValid = false, backValid = false, cloudLeap = false;
    double nextTime = 0, cloudSeen = -1e30;
    float cloudMix(double t) const { return nextValid ? (float)std::clamp((t - cloudTime) / (nextTime - cloudTime), 0.0, 1.0) : 0.0f; }
    bool cloudsReady = false;
    int cloudFirst = 0;       // faces done of the very first map
    bool shown = false;       // its terrain has been drawn before
    double cloudTime = -1e30;  // time of the displayed map
    double cloudBuildTime = 0; // time of the map being built
    int cloudFace = 6;         // next face of the map being built (6 = idle)
    const Texture& cloudTex() const { return clouds[cloudFront]; }
    const Texture& highTex() const { return high[cloudFront]; }
    uint32_t lastFrame = 0;
    float priority = 0;
    Body body;  // copy used to start generation
};

class PlanetRenderer {
public:
    bool init(Renderer& r);
    void reload();
    // Prepares resources; returns true when the LOD terrain can draw this body.
    bool wantsBody(const Body& b, double pixelRadius);
    bool renderBody(Renderer& r, const FrameView& v, const StarSystem& sys, int index, double simTime,
                    const vec3& lightDir, float irradiance, const vec3& lightColor);
    void renderAtmospheres(Renderer& r, const FrameView& v, const StarSystem& sys, double simTime);
    // Rain or snow around the camera when it is below precipitating clouds.
    void renderPrecipitation(Renderer& r, const FrameView& v, const StarSystem& sys, double simTime);
    // Weather where the camera is (updated every few frames).
    struct LocalWeather {
        uint64_t body = 0;
        vec4 w{0.0f};       // cover, type, precipitation (dust on deserts), storm
        vec4 high{0.0f};    // high cloud, its kind, middle cloud, its kind
        float ground = 0;   // elevation (m)
        float groundTempC = 15.0f;
        bool belowBase = false;
        bool snow = false;
        dvec3 windB{0.0};     // wind near the ground with gusts (body frame, m/s)
        dvec3 windMeanB{0.0}; // the same without gusts
        double windSpeed = 0, windFromDeg = 0; // speed, and compass direction it blows from
        float hail = 0, hailMm = 0; // how hard it hails (0..1), size of the stones
        double water = -1e9;        // water level under the camera (m above datum)
        double tornadoPerHour = 0;  // chance of a tornado touching down within ~30 km in an hour
        double spoutPerHour = 0;    // the same for a waterspout
        double fall = 1;            // fall speeds relative to the Earth's
        // The air (see airmass.glsl) and the water under it.
        double airC = 15, humidity = 0.6, waterHere = 0, waterC = 15;
        double lift = 0, sink = 0, heat = 0, chill = 0;
        vec4 oro{0.0f};             // what the land around does to the clouds (orography.glsl)
        double fog = 0;             // 0..1 around the camera
    };
    void updateLocalWeather(const FrameView& v, const StarSystem& sys, double simTime);
    // A square of land with the weather it had when last looked at.
    struct TwisterCell { int64_t x, y, slot; dvec3 dir; weather::VortexOdds odds; dvec3 drift; double seen = -1e9; };
    // A tornado, waterspout or dust devil near the camera.
    struct Twister {
        TwisterCell cell;        // where its dice were cast
        weather::Vortex kind = weather::Vortex::Tornado;
        dvec3 dirB{0, 0, 1};     // where it stands (body frame)
        double foot = 0;         // radius from the centre to the ground there (m)
        double height = 1000;    // to the cloud base (m)
        double r0 = 50, rTop = 300; // radii (m)
        double ef = 0;           // strength on the enhanced Fujita scale
        double grow = 1;         // 0..1
        double turns = 0;        // angle turned (rad)
        double wind = 40;        // peak wind (m/s)
        dvec3 lean{0.0};
        double distance = 0;     // from the camera (m)
    };
    // Maps made, of the land and (where there are clouds) of the weather.
    bool ready(const Body& b) const {
        auto it = planets_.find(b.id);
        return it != planets_.end() && it->second->macro && (!b.atm.clouds || it->second->cloudsReady);
    }
    const std::vector<Twister>& twisters() const { return twisters_; }
    // Every one on the day side of a body right now (for the script and tests),
    // and how many cells had a storm fit for one.
    std::vector<Twister> findTwisters(const Body& b, const dvec3& sunB, double simTime, weather::Vortex kind, int* cells);
    // Testing: one at a distance (m) ahead of the camera; ef < 0 ends it.
    void holdTwister(const Body& b, const Twister& t);
    void forceTwister(weather::Vortex kind, double distance, double ef) { forced_ = {kind, distance, ef, true}; }
    void updateTwisters(const FrameView& v, const StarSystem& sys, double simTime);
    // Lightning: flashes in thunderstorm cells (lighting the clouds) and bolts
    // to the ground near the camera.
    void updateLightning(const FrameView& v, const StarSystem& sys, double simTime);
    void renderLightning(Renderer& r, const FrameView& v, const StarSystem& sys, double simTime);
    const LocalWeather& localWeather() const { return localWx_; }
    // Moons and planets standing between a body and its star.
    void setEclipses(Shader& s, const StarSystem& sys, int index, double simTime);
    double surfaceHeight(const Body& b, const dvec3& dirBody);
    // How far the patterns of its clouds have drifted by now, 11 vectors (see PlanetGpu; null: none yet).
    std::vector<dvec3*> cloudDrift(const Body& b);
    float gone = 0.0f;       // how far the sky of a giant (GiantRenderer) stands for the air of ...
    uint64_t goneBody = 0;   // ... this one
    const Texture& cloudNoise() { ensureCloudNoise(); return cloudNoise_; }
    const PlanetMacro* macro(uint64_t id) const {
        auto it = planets_.find(id);
        return it == planets_.end() ? nullptr : it->second->macro.get();
    }
    void beginFrame(uint32_t frame) {
        frame_ = frame;
        budget_ = chunkBudget;
        lastDrawn = chunksDrawn;
        lastGenerated = chunksGenerated;
        chunksDrawn = chunksGenerated = 0;
    }
    int lastDrawn = 0, lastGenerated = 0;
    int poolUsed() const { return POOL - (int)free_.size(); }
    static int poolSize() { return POOL; }
    // Weather (cover, cloud type, precipitation, storms) at body-frame directions,
    // read back synchronously. False if the body has no weather map yet.
    struct AirProbe {
        vec4 oro;  // orography.glsl
        vec4 air;  // temperature (C), relative humidity, how much is water, its temperature
        vec4 past; // lifted (m), sunk (m), warmed by water, cooled by it
    };
    // raw: how ripe the air is for storms, instead of the storms that are there.
    bool probeWeather(const Body& b, const std::vector<vec3>& dirs, std::vector<vec4>& out, std::vector<vec4>* high = nullptr,
                      std::vector<AirProbe>* air = nullptr, bool raw = false);
    // Thunderstorms around the camera, one by one (planet_storms.cpp).
    struct StormLook {
        double radius = 0, top = 0;                        // of the tower (m; fraction of the cloud layer)
        double anvil = 0, anvilRadius = 0, anvilOff = 0;   // thickness 0..1, radius, how far it trails off (m)
        double rain = 0;                                   // 0..1
    };
    struct Storm {
        int64_t x = 0, y = 0, slot = -1;
        dvec3 dir{0, 0, 1}, drift{0.0};   // where it is born (body frame), how it moves (m/s)
        double birth = 0, life = 0;       // s
        double radius = 5000, top = 0.9, power = 0, seed = 0;
        bool anvil = true;
        double age(double t) const;       // 0..1
        dvec3 at(double t, double bodyRadius) const;
        StormLook look(double t) const;
        const char* stage(double t) const;
    };
    const std::vector<Storm>& storms() const { return stormsNow_; }
    void forceStorm(const Body& b, const dvec3& dirB, double simTime, double age, double power);
    // Lets time pass for a planet that is not being drawn (its season and its weather), so that
    // a map can show them.
    void keepLive(Renderer& r, const StarSystem& sys, int index, double simTime);
    static double daySwing(const Body& b) { return diurnalSwing(b); }
    std::shared_ptr<PlanetMacro> macroShared(uint64_t id) const {
        auto it = planets_.find(id);
        return it == planets_.end() ? nullptr : it->second->macro;
    }
    const weather::Season* season(uint64_t id) const {
        auto it = planets_.find(id);
        return it == planets_.end() || !it->second->macro ? nullptr : &it->second->season;
    }
    dvec3 localWind(const Body& b, const dvec3& dirB, double t, double above) const;
    // The clouds overhead by their names ("Cumulus, cirrus").
    std::string cloudNames(const Body& b) const;

    float lodPixels = 640.0f; // split chunks wider than this on screen (64 cells each)
    int debugMode = 0;
    bool terrainShadows = true, cloudShadows = true, highClouds = true;
    bool fineClouds = false; // look at every 4th pixel of the clouds each frame, not every 9th
    int chunkBudget = 24;
    int chunksDrawn = 0;
    // What was renewed since last cleared, to find what makes the picture jump: bits 0-3 terrain
    // shadow maps, 4-5 cloud shadows, 6 weather here, 7 fog and ridge clouds, 8 weather maps,
    // 9 clouds started afresh, 10 terrain chunks.
    uint32_t events = 0;
    int chunksGenerated = 0;
    size_t pendingMacros() const;

private:
    std::unordered_map<uint64_t, std::unique_ptr<PlanetGpu>> planets_;
    Shader gen_, shade_, terrain_, lutGen_, atmo_, cloudGen_, cloudVol_, cloudNoiseGen_, probe_;
    GLuint probeIn_ = 0, probeOut_ = 0;
    Shader precip_;
    GLuint emptyVao_ = 0;
    LocalWeather localWx_;
    std::vector<Twister> twisters_;
    struct Forced { weather::Vortex kind; double distance, ef; bool fresh = false; } forced_{weather::Vortex::None, 0, -1, false};
    Twister forcedAt_;
    double twisterScan_ = -1e9, twisterSim_ = 0;
    std::vector<TwisterCell> twisterCells_;
    // Those that have touched down live out their time, whatever the weather
    // map makes of their storm meanwhile.
    std::vector<TwisterCell> twisterStanding_;
    uint64_t twisterBody_ = 0;
    bool makeTwister(const Body& b, const PlanetMacro& m, const TwisterCell& c, double simTime, Twister& out) const;
    weather::Site siteAt(const Body& b, const PlanetMacro& m, const dvec3& dir, const vec4& w, const AirProbe& air, const dvec3& sunB) const;
    // Land, water and seasons under the weather (planet_air.cpp).
    void updateSeason(PlanetGpu& pg, const StarSystem& sys, int index, double simTime);
    void setSeasonUniforms(Shader& s, const PlanetGpu& pg);
    void setAirUniforms(Shader& s, const PlanetGpu& pg, const Body& b, double t);
    static double diurnalSwing(const Body& b); // of the temperature of dry ground (C)
    void updateOrography(const StarSystem& sys, int index, const dvec3& camBody, double simTime);
    void setOroUniforms(Shader& s, uint64_t body, int unit);
    struct ReliefPatch {
        std::atomic<bool> done{false};
        uint64_t body = 0;
        dvec3 n, e1, e2;
        double half = 0;      // half width over the radius
        std::vector<vec2> h;  // level of ground or water (m above datum), 1 on water
        float lo = 0, hi = 0;
    };
    void updateStorms(const StarSystem& sys, int index, const dvec3& camBody, double simTime, double now);
    // The clouds around the camera, worked out ahead (planet_field.cpp).
    static constexpr double FIELD_REACH = 145000.0; // as far as they are volumes (m)
    static constexpr float CLOUD_DENSITY = 0.045f;  // extinction of the densest cloud (1/m)
    struct FieldBox {
        bool valid = false;
        dvec3 n{0, 0, 1}, e1{1, 0, 0}, e2{0, 1, 0}, ref{0.0}; // middle and axes; the drift of the patterns when it was set down
        dvec2 shift{0.0};                                     // how far the wind has carried it since (m)
        int step = 0;                                         // which piece of it is next to be renewed
    };
    FieldBox box_[3];
    Texture field_, fieldColumn_, fieldLight_, fieldTop_, fieldReach_;
    Shader cloudGrid_, cloudLight_, cloudReach_;
    // The same for the layers above, as a map (high_grid.comp).
    static constexpr double HIGH_HALF = 30000.0;
    static constexpr int HIGH_N = 1024;
    FieldBox highBox_;
    Texture highMap_;
    Shader highGrid_;
    uint64_t highBody_ = 0;
    double highTime_ = 0, highKept_ = 0;
    bool highJumped_ = false;
    vec2 highWas_{0.0f};
    struct HighNow { vec2 R{0.0f}, near{0.0f}; float windStrong = 0.0f; };
    void updateHighMap(PlanetGpu& pg, const Body& b, const dvec3& camBody, const dvec3& sunB, double simTime, const HighNow& now, const Texture& noise);
    void setHighMap(Shader& s, int unit);
    dvec3 highRef_[2]{};
    dvec2 highShift_[2]{};
    // Lets the clouds of a planet drift and live on.
    void driftClouds(PlanetGpu& pg, const Body& b, const dvec3& camBody, double simTime);
    void setHighDrift(Shader& s, const PlanetGpu& pg);
    uint64_t fieldBody_ = 0;
    double fieldTime_ = 0, fieldMap_ = 0;
    uint32_t fieldTurn_ = 0;
    int stormsSudden_ = 0;     // storms that were set down, or came with a tornado
    bool fieldJumped_ = false;
    bool updateCloudField(PlanetGpu& pg, const Body& b, const dvec3& camBody, const dvec3& sunB, double simTime);
    void setBoxes(Shader& s);
    void setFieldUniforms(Shader& s, uint64_t body, int unit, int unitColumn, int unitLight);
    void setStormUniforms(Shader& s, uint64_t body, int unit);
    void setWeatherUniforms(Shader& s, const PlanetGpu& pg, int unit, int unitNext, double t);
    // The map that follows cloudTex() or highTex(), for shaders that fade from one to the
    // other (they would jump every quarter of an hour), and how far now lies between them.
    void setNextMap(Shader& s, const char* name, const PlanetGpu& pg, bool high, int unit, double t);
    std::vector<Storm> storms_, stormsNow_;
    Storm forcedStorm_;
    Shader stormMap_;
    Texture stormTex_;
    uint64_t stormMapBody_ = 0;
    double stormScan_ = -1e9, stormSim_ = 0, stormHalf_ = 0;
    dvec3 stormN_{0, 0, 1}, stormE1_{1, 0, 0}, stormE2_{0, 1, 0}, stormSeen_{0, 0, 1}, stormAlong_{1, 0, 0};
    std::shared_ptr<ReliefPatch> relief_, reliefJob_;
    Shader oro_;
    Texture reliefTex_, oroTex_;
    uint64_t oroBody_ = 0;
    // What the land around the camera does to the clouds comes and goes little by little, unless
    // the camera has just been put there.
    double oroFade_ = 0.0, oroClock_ = 0.0, oroJump_ = -1e9; // 0..1; wall clock now, and when the camera last leapt (s)
    uint64_t oroNear_ = 0;
    dvec3 oroCam_{0.0};
    void fadeOrography(const Body* b, const dvec3& camBody, double now);
    float oroHeat_ = 0.0f; // 0..1, see orography.glsl
    uint32_t oroFrame_ = 0;
    double oroTime_ = -1e30;
    float fogLand_ = 0, fogSea_ = 0, hazeHumid_ = 1;
    Shader splash_, haze_;
    Texture hazeL_, hazeT_;
    float hailCover_ = 0;
    double lastHail_ = -1;
    dvec3 precipDrift_{0.0}, hailDrift_{0.0}, windSmooth_{0.0};
    double lastPrecipTime_ = -1.0;
    struct Flash {
        uint64_t body = 0;
        dvec3 posB{0.0};          // in the cloud, body frame (m from the centre)
        double start = 0, dur = 0; // wall clock
        float strokes[4] = {0, 0, 0, 0};
        int nStrokes = 1;
        float strength = 1;
        std::vector<dvec3> bolt;  // segment end points (pairs), body frame
        dvec3 light[4];           // four places along it
        std::vector<float> boltW; // per segment: width (px)
        std::vector<float> boltB; // per segment: brightness
    };
    std::vector<Flash> flashes_;
    struct StormCell {
        dvec3 dirB;
        float intensity;
    };
    std::vector<StormCell> stormCells_;
    uint64_t stormBody_ = 0;
    double stormScanTime_ = -1e9, lastLightningTime_ = -1.0, forceFlashTime_ = -1e9;
    uint64_t lightningRng_ = 0x9e3779b97f4a7c15ull;
    Shader bolt_;
    GLuint boltSsbo_ = 0;
    float flashIntensity(const Flash& f, double now) const;
    // Hands the flashes and bolts of now to a shader (lightning.glsl). unit: what 1 W/m2 is there; shown: how
    // bright white in so much light is on the screen now. Returns whether there are any.
    bool setLightning(Shader& s, uint64_t body, double now, const dvec3& camB, double unit, double shown, bool clouds, const vec3& color);
    double rnd(); // 0..1, for lightning
    size_t probeCap_ = 0;
    // Volumetric clouds: tileable noise; what the march saw this frame, at half
    // resolution (light and transmittance, distance); and the full picture put
    // together from it over the frames, which the atmosphere pass composites (two
    // of them, alternating).
    Texture cloudNoise_, cloudRawCol_, cloudRawDist_, cloudRawGlow_, cloudCol_[2], cloudDist_[2];
    Framebuffer cloudRawFbo_, cloudFbo_[2];
    Shader cloudResolve_;
    int cloudCur_ = 0;
    int cloudW_ = 0, cloudH_ = 0;
    int cloudBlock_ = 3;          // of how many pixels squared one is looked at each frame
    // How long the graphics take over the clouds; where that is very long they look at fewer pixels.
    GLuint cloudTimer_ = 0;
    int cloudTimerBlock_ = 3;
    uint32_t cloudTimed_ = 0;     // the frame being timed, 0 none
    double cloudMs_ = 0;          // of a pass over every 9th pixel, smoothed
    uint32_t cloudBlockSince_ = 0;
    void chooseCloudBlock();
    struct CloudHistory {
        uint64_t body = 0;
        uint32_t frame = 0;
        double time = 0;
        mat4 viewProj{1.0f};
        dmat3 bodyRot{1.0};
        dvec3 centerRel{0.0};
    } cloudPrev_;
    bool cloudNoiseReady_ = false;
    void ensureCloudTargets(int w, int h);
    void ensureCloudNoise();
    // Shadows on the body nearest to the camera. Terrain: cascades of square
    // depth maps seen from the sun, redrawn only when something moved.
    static constexpr int CASCADES = 4, SHADOW_SIZE = 2048;
    struct Cascade {
        bool valid = false;
        dvec3 center{0.0};             // body frame (m)
        dvec3 right{1, 0, 0}, up{0, 1, 0}, sun{0, 0, 1};
        double radius = 1, depth = 1;  // half width and half depth (m)
        uint32_t frame = 0;            // last redrawn
    };
    Cascade cascades_[CASCADES];
    int cascadeCount_ = 0;
    uint64_t shadowBody_ = 0;
    Shader depth_;
    Texture shadowTex_;
    Framebuffer shadowFbo_[CASCADES];
    GLuint shadowInst_ = 0;
    void updateShadows(Renderer& r, const FrameView& v, PlanetGpu& pg, const Body& b, const dvec3& camBody, const dvec3& fwdB,
                       const dvec3& sunB);
    void setShadowUniforms(Shader& s, uint64_t body, const dvec3& camBody, double sunAngR);
    // Clouds: their transmittance towards the sun over the surroundings.
    static constexpr int CLOUD_SHADOW_SIZE = 512;
    Shader cloudShadow_;
    Texture cloudShadowTex_;
    struct CloudShadowMap {
        dvec3 n{0, 0, 1}, e1{1, 0, 0}, e2{0, 1, 0};
        bool valid = false;
        uint32_t frame = 0;
        double time = 0;
    } csMap_[2];
    uint64_t csBody_ = 0;
    void updateCloudShadow(PlanetGpu& pg, const Body& b, const dvec3& camBody, const dvec3& sunB, double simTime);
    void setCloudShadowUniforms(Shader& s, uint64_t body);
    static constexpr int POOL = 1536;
    Texture poolP_, poolW_, poolN_, poolM_, poolM2_;
    Texture scratch_[3];
    static constexpr int SCRATCH_LAYERS = 32;
    int scratchNext_ = 0;
    std::vector<TerrainNode*> owner_;
    std::vector<int> free_;
    GLuint gridVao_ = 0, gridVbo_ = 0, gridIbo_ = 0;
    int gridIndexCount_ = 0;
    GLuint riverSsbos_[32] = {}, instSsbo_ = 0;
    uint32_t frame_ = 0;
    int budget_ = 0;
    int activeJobs_ = 0;

    PlanetGpu& get(const Body& b);
    void startMacro(PlanetGpu& pg, const Body& b);
    void upload(PlanetGpu& pg);
    void ensureLut(PlanetGpu& pg, const Body& b);
    void updateClouds(Renderer& r, PlanetGpu& pg, const Body& b, double simTime, bool full);
    int allocLayer(TerrainNode* n);
    void freeNode(TerrainNode* n);
    void generate(Renderer& r, PlanetGpu& pg, const Body& b, TerrainNode* n);
    void makeChildren(TerrainNode* n, const PlanetMacro* m, double radius);
    void setAtmoUniforms(Shader& s, const Body& b);
    bool cloudsAreVolumes(const PlanetGpu& pg, const Body& b, double camR, double pxAngle) const;
    void scheduleMacros();
    std::vector<TerrainNode*> lastDraw_;
public:
    void validate(const Body& b);
    // Do the chunks on screen meet along their edges? Logs the worst steps.
    void checkSeams(const Body& b, int show);
private:
};
