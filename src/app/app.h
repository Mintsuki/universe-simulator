#pragma once

#include "app/system_map.h"
#include "app/world_map.h"
#include "core/math.h"
#include "render/renderer.h"
#include "render/galaxy_renderer.h"
#include "render/starfield_renderer.h"
#include "universe/universe.h"
#include "universe/stars.h"
#include <SDL3/SDL.h>
#include <memory>
#include <string>
#include <vector>
#include <deque>

class World;
class SystemRenderer;

struct AppOptions {
    std::string seed = "1";
    int width = 1600, height = 900;
    std::string script;
    bool fullscreen = false;
};

struct Selection {
    enum Kind { None, GalaxyK, StarK, BodyK } kind = None;
    uint64_t id = 0;   // galaxy id / star id / body id
    int body = -1;     // body index in the active system
    Galaxy galaxy;
    StarDesc star;
};

class App {
public:
    explicit App(const AppOptions& o);
    ~App();
    int run();

    // Navigation helpers (also used by scripts).
    void setSeed(const std::string& s);
    void gotoHome();
    void select(const Selection& s);
    // The k-th nearest black hole or neutron star among the loaded ones (the
    // current system's excepted); false if there is none.
    bool findCompact(StarKind kind, int k, StarDesc& out) const;
    // Camera at a distance (in GM/c^2) from a black hole or neutron star, at an
    // angle above its equator.
    void compactView(int body, double distM, double elevDeg, double azDeg);
    void startGoto();
    void lookAt(const dvec3& worldDir, const dvec3* up = nullptr);
    void attachToBody(int index);

private:
    AppOptions opt_;
    SDL_Window* window_ = nullptr;
    SDL_GLContext gl_ = nullptr;
    bool running_ = true;
    int width_ = 0, height_ = 0;

    Renderer renderer_;
    GalaxyRenderer galaxyRenderer_;
    StarfieldRenderer starRenderer_;
    std::unique_ptr<SystemRenderer> systemRenderer_;
    std::unique_ptr<World> world_;

    // Camera
    struct Camera {
        BigPos pos;
        dquat orient{1, 0, 0, 0};
        double fovY = 60.0 * units::PI / 180.0;
        dvec3 vel{0};
    } cam_;
    double speed_ = 1.0e6;       // m/s, set with the wheel and by nothing else
    double currentSpeed_ = 0.0;
    double nearestStarLy_ = -1.0;
    float starBrightness_ = 1.0f;
    // Reference frame the camera moves with (a body of the active system).
    uint64_t camFrameId_ = 0;
    bool camCorot_ = false;
    dvec3 camLocalPos_{0};
    dquat camLocalRot_{1, 0, 0, 0};
    double camTime_ = 0.0; // when that was so (simulated seconds)
    double scaleDist_ = 1.0;  // to the nearest surface or star (m)
    // Newtonian ship mode: the camera is a spacecraft in the N-body field.
    bool shipMode_ = false;
    bool landed_ = false;
    double thrustG_ = 1.0;     // thrust in g
    int landedBody_ = -1;
    dvec3 landedLocal_{0};     // landed position in the body frame
    void updateShip(double dt);
    void toggleShip();
    void circularize();
    bool mouseLook_ = false;
    float mouseDownX_ = 0, mouseDownY_ = 0;
    bool mouseDragged_ = false;
    double pendingYaw_ = 0, pendingPitch_ = 0;  // mouse look, applied in updateCamera
    double pendingOrbitX_ = 0, pendingOrbitY_ = 0;  // right-drag orbit around the selection
    int dragButton_ = 0;
    int clicks_ = 0; // the last press of a button made it so many in quick succession
    dvec3 scriptMove_{0.0};
    int scriptMoveFrames_ = 0;

    // Travel animation
    struct Travel {
        bool active = false;
        double t = 0, duration = 1;
        dvec3 startOffset{0}; // camera relative to target at start
        double endDist = 1;
        dquat startRot, endRot;
        dvec3 endDir{0};      // direction to arrive from (0: straight in)
        Selection to;         // (no matter what is selected meanwhile)
    } travel_;

    Selection sel_;
    bool showUi_ = true;
    int foundWorld_ = 0; // body found by the script command findworld
    bool showSettings_ = false;
    bool showHelp_ = false;
    WorldMap map_;
    // The cursor command: where it points, for how many frames more, and what the mouse and the
    // keys do next, an event a frame.
    float cursorX_ = 0, cursorY_ = 0;
    int cursorHeld_ = 0;
    std::deque<SDL_Event> hands_;
    uint64_t mapBody_ = 0; // the world it shows
    dvec3 mapLook_{0.0};   // zoom, latitude, longitude asked for by a script ...
    int mapLookIn_ = 0;    // ... in this many frames
    void toggleMap();
    void drawMap();
    char seedBuf_[128] = {0};
    double fps_ = 0, frameMs_ = 0;
    double wallTime_ = 0;
    uint32_t frame_ = 0;

    // Script
    std::deque<std::string> script_;
    struct GiantStorm { int body = -1; double age = 0.4, dist = 3e5, alt = 5e4, pitch = 0.0, turn = 60.0; float seed = 0; dvec3 dir{0}, from{0}; } giantStorm_; // see the command "giantstorm"
    double listenSince_ = -1.0, listenSaid_ = 0.0; // see the script command "listen"
    int scriptWait_ = 0;
    std::string pendingShot_;
    // The flicker command watches the picture for some frames: what jumps, what trembles, and
    // what had been renewed in the frames where it did.
    struct FlickerWatch {
        int left = 0, frames = 0;
        bool touched = false; // keys or mouse used meanwhile
        std::string label, path;
        std::vector<uint8_t> last, last2;       // brightness of the frames before, by pixel
        std::vector<float> tremble, mean;       // by pixel: how far off the way from last to next, summed; brightness
        std::vector<std::vector<float>> blocks; // brightness of 4x4 blocks, by frame
        std::vector<uint32_t> events;           // PlanetRenderer::events, by frame
        std::vector<double> time;               // wall clock (s)
    } flicker_;
    void watchFlicker();

    bool initWindow();
    void handleEvent(const SDL_Event& e);
    void updateCamera(double dt);
    void applyMouseLook();
    void updateCamFrame();
    void updateTravel(double dt);
    void computeScaleDistance();
    void pick(float x, float y);
    void drawUi();
    void drawLabels(const FrameView& v);
    void drawBodyList();
    void drawSystemMap();
    void drawSystemSide();
    SystemMap systemMap_;
    bool inSystemView() const; // it is on the screen: keys and mouse are for it
    bool showLabels_ = false;
    void runScript();
    void saveScreenshot(const std::string& path);
    BigPos placeOf(const Selection& what) const;
    BigPos selectionPos() const { return placeOf(sel_); }
    BigPos selectionPosFor(int bodyIndex) const;
    double selectionRadius() const;
    FrameView makeView();
};
