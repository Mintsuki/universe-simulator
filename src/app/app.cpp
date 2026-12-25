#include "planet/weather.h"
#include "system/giant_weather.h"
#include "app/app.h"
#include "system/small_bodies.h"
#include "system/compact.h"
#include "render/compact_renderer.h"
#include "world/world.h"
#include "system/system.h"
#include "render/system_renderer.h"
#include "render/planet_renderer.h"
#include "planet/shared.h"
#include "core/log.h"
#include "core/rng.h"
#include "core/jobs.h"
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_opengl3.h>
#include <stb/stb_image_write.h>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <algorithm>
#include <array>
#include <numeric>

using namespace units;

// What people call it: small bodies going round a planet are moons, whatever they are made of.
static const char* kindName(const Body& b) { return b.small && b.level == 2 ? "Small moon" : bodyTypeName(b.type); }

App::App(const AppOptions& o) : opt_(o) {}

App::~App() {
    world_.reset();
    systemRenderer_.reset();
    if (gl_) {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        SDL_GL_DestroyContext(gl_);
    }
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

bool App::initWindow() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        LOGE("SDL_Init: %s", SDL_GetError());
        return false;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (opt_.fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
    window_ = SDL_CreateWindow("Universe Simulator", opt_.width, opt_.height, flags);
    if (!window_) {
        LOGE("SDL_CreateWindow: %s", SDL_GetError());
        return false;
    }
    gl_ = SDL_GL_CreateContext(window_);
    if (!gl_) {
        LOGE("SDL_GL_CreateContext: %s", SDL_GetError());
        return false;
    }
    SDL_GL_MakeCurrent(window_, gl_);
    // In step with the display, but a frame that comes late is shown at once instead of waiting
    // for the next turn (that would drop 25 frames a second to 20), where the driver can.
    if (!SDL_GL_SetSwapInterval(-1)) {
        SDL_GL_SetSwapInterval(1);
        LOGI("no adaptive sync here: late frames wait for the display");
    }
    LOGI("OpenGL %s on %s", (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_RENDERER));
    if (getenv("GL_DEBUG")) {
        // Driver messages for errors and warnings, reported at the failing call.
        glEnable(GL_DEBUG_OUTPUT);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(
            [](GLenum, GLenum type, GLuint, GLenum severity, GLsizei, const GLchar* msg, const void*) {
                if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) return;
                LOGW("GL debug (type 0x%x): %s", type, msg);
            },
            nullptr);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.MouseDoubleClickTime = 0.5f, io.MouseSingleClickDelay = 0.6f; // (as in the sky)
    // (No keyboard navigation of the panels: it would keep every key from the simulator as soon
    // as one of them has been clicked. Only text fields get the keyboard to themselves.)
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 6.0f;
    st.FrameRounding = 4.0f;
    st.Colors[ImGuiCol_WindowBg].w = 0.72f;
    const char* fonts[] = {"/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf",
                           "/usr/share/fonts/liberation/LiberationSans-Regular.ttf"};
    for (const char* f : fonts) {
        if (FILE* fp = fopen(f, "rb")) {
            fclose(fp);
            io.Fonts->AddFontFromFileTTF(f, 16.0f);
            break;
        }
    }
    ImGui_ImplSDL3_InitForOpenGL(window_, gl_);
    ImGui_ImplOpenGL3_Init("#version 430");
    return true;
}

void App::setSeed(const std::string& s) {
    opt_.seed = s;
    snprintf(seedBuf_, sizeof seedBuf_, "%s", s.c_str());
    uint64_t seed = hashString(s);
    world_ = std::make_unique<World>(seed);
    sel_ = Selection();
    travel_.active = false;
    gotoHome();
}

void App::gotoHome() {
    const StarDesc* hs = world_->homeStar();
    if (!hs) {
        cam_.pos = world_->universe.home().pos + dvec3(0, 0, world_->universe.home().radius * LY * 2.0);
        return;
    }
    world_->activateSystem(*hs);
    StarSystem& sys = *world_->system;
    int planet = -1;
    for (size_t i = 0; i < sys.bodies.size(); i++)
        if (sys.bodies[i].type == BodyType::Terrestrial && sys.bodies[i].level == 1) { planet = (int)i; break; }
    if (planet < 0) planet = 0;
    const Body& b = sys.bodies[planet];
    dvec3 toStar = glm::normalize(sys.bodies[0].pos - b.pos);
    dvec3 side = glm::normalize(glm::cross(toStar, b.spinAxis));
    dvec3 dir = glm::normalize(toStar * 0.8 + side * 0.5 + b.spinAxis * 0.3);
    cam_.pos = sys.bodyPos(planet) + dir * (b.radius * 3.2);
    cam_.vel = dvec3(0);
    lookAt(-dir);
    Selection s;
    s.kind = Selection::BodyK;
    s.id = b.id;
    s.body = planet;
    select(s);
    attachToBody(planet);
}

void App::attachToBody(int i) {
    StarSystem& sys = *world_->system;
    const Body& b = sys.bodies[i];
    double r = glm::length(cam_.pos - sys.bodyPos(i));
    camFrameId_ = b.id;
    camCorot_ = b.type != BodyType::Star && r < b.radius * 3.0;
    dquat q = camCorot_ ? b.orientation(world_->simTime) : dquat(1, 0, 0, 0);
    dquat qi = glm::inverse(q);
    camLocalPos_ = qi * (cam_.pos - sys.bodyPos(i));
    camLocalRot_ = glm::normalize(qi * cam_.orient);
    camTime_ = world_->simTime;
}

void App::lookAt(const dvec3& worldDir, const dvec3* upVec) {
    dvec3 f = glm::normalize(worldDir);
    dvec3 upHint = upVec ? *upVec : cam_.orient * dvec3(0, 1, 0);
    if (std::abs(glm::dot(upHint, f)) > 0.99) upHint = glm::abs(f.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0);
    dvec3 back = -f;
    dvec3 right = glm::normalize(glm::cross(upHint, back));
    dvec3 up = glm::cross(back, right);
    cam_.orient = glm::normalize(glm::quat_cast(dmat3(right, up, back)));
    // Keep the orientation relative to the attached body in step, or the next
    // frame's re-attachment would undo it.
    if (world_->system && camFrameId_) {
        int bi = world_->system->findById(camFrameId_);
        if (bi >= 0) {
            const Body& b = world_->system->bodies[bi];
            dquat q = camCorot_ ? b.orientation(world_->simTime) : dquat(1, 0, 0, 0);
            camLocalRot_ = glm::normalize(glm::inverse(q) * cam_.orient);
        }
    }
}

void App::select(const Selection& s) { sel_ = s; }

bool App::inSystemView() const { return systemMap_.visible && showUi_ && world_->system; }

BigPos App::placeOf(const Selection& what) const {
    switch (what.kind) {
    case Selection::GalaxyK: return what.galaxy.pos;
    case Selection::StarK: {
        if (world_->system && world_->system->star.id == what.star.id) return world_->system->bodyPos(0);
        const Galaxy* g = world_->universe.findById(what.star.galaxyId);
        return g ? g->fromLocalLy(what.star.posLy) : cam_.pos;
    }
    case Selection::BodyK:
        if (world_->system) {
            int i = world_->system->findById(what.id);
            if (i >= 0) return world_->system->bodyPos(i);
        }
        return cam_.pos;
    default: return cam_.pos;
    }
}

double App::selectionRadius() const {
    switch (sel_.kind) {
    case Selection::GalaxyK: return sel_.galaxy.radius * LY;
    case Selection::StarK: return std::max((double)sel_.star.radius * R_SUN, 1e4);
    case Selection::BodyK:
        if (world_->system) {
            int i = world_->system->findById(sel_.id);
            if (i >= 0) return world_->system->bodies[i].radius;
        }
        return 1.0;
    default: return 1.0;
    }
}

static bool isCompactBody(const Body& b) {
    return b.type == BodyType::Star && (b.star.kind == StarKind::BlackHole || b.star.kind == StarKind::NeutronStar);
}

bool App::findCompact(StarKind kind, int k, StarDesc& out) const {
    if (!world_->host) return false;
    dvec3 camLy = world_->host->toLocalLy(cam_.pos);
    std::vector<std::pair<double, const StarDesc*>> list;
    for (auto& sec : world_->stars.sectors())
        for (auto& st : sec->stars)
            if (st.kind == kind && !(world_->system && world_->system->star.id == st.id)) list.push_back({glm::length(st.posLy - camLy), &st});
    if (k >= (int)list.size()) return false;
    std::sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.first < b.first; });
    out = *list[k].second;
    return true;
}

void App::compactView(int i, double distM, double elevDeg, double azDeg) {
    StarSystem& sys = *world_->system;
    const Body& b = sys.bodies[i];
    double el = elevDeg * PI / 180.0, az = azDeg * PI / 180.0, M = compact::gravRadius(b.mass);
    dvec3 d = b.axisFrame * dvec3(std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el));
    dvec3 up = b.spinAxis;
    cam_.pos = sys.bodyPos(i) + d * (distM * M);
    cam_.vel = dvec3(0);
    lookAt(-d, &up);
    attachToBody(i);
}

void App::startGoto() {
    if (sel_.kind == Selection::None) return;
    BigPos target = selectionPos();
    dvec3 off = cam_.pos - target;
    double d0 = glm::length(off);
    double R = selectionRadius();
    double endDist;
    switch (sel_.kind) {
    case Selection::GalaxyK: endDist = R * 2.2; break;
    case Selection::StarK: endDist = std::max(R * 12.0, 0.02 * AU); break;
    default: endDist = R * 3.5; break;
    }
    travel_.endDir = dvec3(0);
    if (sel_.kind == Selection::BodyK && world_->system) {
        int i = world_->system->findById(sel_.id);
        if (i >= 0 && isCompactBody(world_->system->bodies[i])) {
            // From a little above the disk, far enough to see its bright part whole.
            const Body& b = world_->system->bodies[i];
            double M = compact::gravRadius(b.mass);
            endDist = b.diskOuter > 0 ? 55.0 * M : std::max(b.radius * 6.0, 25.0 * M);
            dvec3 ax = b.spinAxis, d = glm::normalize(off);
            dvec3 flat = d - ax * glm::dot(d, ax);
            if (glm::length(flat) < 1e-3) flat = glm::cross(ax, dvec3(0.31, 0.72, 0.62));
            double el = 13.0 * PI / 180.0;
            travel_.endDir = glm::normalize(flat) * std::cos(el) + ax * (std::sin(el) * (glm::dot(d, ax) < 0 ? -1.0 : 1.0));
        }
    }
    if (d0 < 1e-3) off = cam_.orient * dvec3(0, 0, 1) * endDist, d0 = endDist;
    travel_.active = true;
    travel_.to = sel_;
    travel_.t = 0;
    travel_.startOffset = off;
    travel_.endDist = endDist;
    travel_.duration = std::clamp(1.5 + 0.3 * std::abs(std::log(d0 / endDist)), 1.5, 9.0);
    travel_.startRot = cam_.orient;
    camFrameId_ = 0;
}

void App::updateTravel(double dt) {
    if (!travel_.active) return;
    // (Whatever is selected on the way there; but it may cease to exist.)
    if (travel_.to.kind == Selection::BodyK && (!world_->system || world_->system->findById(travel_.to.id) < 0)) {
        travel_.active = false;
        return;
    }
    travel_.t += dt / travel_.duration;
    double s = std::min(travel_.t, 1.0);
    double e = s * s * (3.0 - 2.0 * s);
    double d0 = glm::length(travel_.startOffset);
    double d = std::exp(lerpd(std::log(d0), std::log(travel_.endDist), e));
    BigPos target = placeOf(travel_.to);
    dvec3 dir = travel_.startOffset / d0;
    if (glm::length2(travel_.endDir) > 0) dir = glm::normalize(glm::mix(dir, travel_.endDir, e));
    cam_.pos = target + dir * d;
    // Turn towards the target during the first part of the trip.
    dquat start = travel_.startRot;
    dquat saved = cam_.orient;
    cam_.orient = start;
    lookAt(-dir);
    dquat goal = cam_.orient;
    double rs = std::min(1.0, s / 0.35);
    rs = rs * rs * (3.0 - 2.0 * rs);
    cam_.orient = glm::normalize(glm::slerp(start, goal, rs));
    (void)saved;
    cam_.vel = dvec3(0);
    if (travel_.t >= 1.0) travel_.active = false;
}

void App::computeScaleDistance() {
    double best = 1e300;
    if (world_->system) {
        StarSystem& sys = *world_->system;
        for (size_t i = 0; i < sys.bodies.size(); i++) {
            const Body& b = sys.bodies[i];
            if (!b.alive) continue;
            double d = glm::length(sys.bodyPos((int)i) - cam_.pos) - b.radius;
            if (b.small && d > 3e9) continue; // (nothing to slow down for)
            if (b.type != BodyType::Star && systemRenderer_) {
                // Altitude above the actual terrain when close.
                dvec3 rel = cam_.pos - sys.bodyPos((int)i);
                if (glm::length(rel) < b.radius * (b.small ? 4.0 : 1.5)) {
                    dvec3 dirBody = glm::inverse(b.orientation(world_->simTime)) * glm::normalize(rel);
                    d -= systemRenderer_->surfaceHeight(*world_, (int)i, dirBody);
                }
            }
            // (Among the clouds of a giant it is their size that counts.)
            if (isGiant(b.type)) d = std::max(d + giants::cloudUnit(b), 0.5 * giants::cloudUnit(b));
            best = std::min(best, std::max(d, 0.5));
        }
    }
    if (world_->host) {
        dvec3 camLy = world_->host->toLocalLy(cam_.pos);
        if (frame_ % 8 == 0 || nearestStarLy_ < 0) {
            const StarDesc* s = world_->stars.nearest(camLy, 2000.0);
            nearestStarLy_ = s ? glm::length(s->posLy - camLy) : 2000.0;
        }
        best = std::min(best, nearestStarLy_ * LY);
    } else {
        for (auto* g : world_->universe.nearby()) {
            double d = glm::length(g->pos - cam_.pos) - g->radius * LY;
            best = std::min(best, std::max(d, g->radius * LY * 0.05));
        }
    }
    scaleDist_ = std::min(best, 5e6 * LY);
}

void App::applyMouseLook() {
    if ((pendingYaw_ != 0 || pendingPitch_ != 0) && !travel_.active)
        cam_.orient = glm::normalize(cam_.orient * glm::angleAxis(pendingYaw_, dvec3(0, 1, 0)) *
                                     glm::angleAxis(pendingPitch_, dvec3(1, 0, 0)));
    pendingYaw_ = pendingPitch_ = 0;

    if ((pendingOrbitX_ != 0 || pendingOrbitY_ != 0) && !travel_.active && !shipMode_ && sel_.kind != Selection::None) {
        // Swing the camera around the selection about the camera's own up and right
        // axes; position and view turn together so the target stays put on screen
        // and at the same distance. Dragging right turns the object to the right.
        BigPos target = selectionPos();
        dvec3 rel = cam_.pos - target;
        dquat r = glm::angleAxis(-pendingOrbitX_, cam_.orient * dvec3(0, 1, 0)) *
                  glm::angleAxis(-pendingOrbitY_, cam_.orient * dvec3(1, 0, 0));
        cam_.pos = target + r * rel;
        cam_.orient = glm::normalize(r * cam_.orient);
    }
    pendingOrbitX_ = pendingOrbitY_ = 0;
}

void App::updateCamera(double dt) {
    if (shipMode_ && world_->system) {
        applyMouseLook();
        updateShip(dt);
        // Keep the frame current so leaving ship mode does not snap back.
        updateCamFrame();
        return;
    }
    StarSystem* sys = world_->system.get();
    // Re-attach to the reference frame so the camera follows its body.
    if (sys && camFrameId_) {
        int bi = sys->findById(camFrameId_);
        if (bi >= 0) {
            const Body& b = sys->bodies[bi];
            if (camCorot_ && isGiant(b.type)) {
                // Nothing to stand on: close by one drifts with the wind, like a balloon.
                const double r = glm::length(camLocalPos_), near = giants::nearness(b, r - b.radius);
                const dquat w = glm::angleAxis(giants::jet(b, std::asin(std::clamp(camLocalPos_.z / r, -1.0, 1.0))) * near * (world_->simTime - camTime_), dvec3(0, 0, 1));
                camLocalPos_ = w * camLocalPos_;
                camLocalRot_ = glm::normalize(w * camLocalRot_);
                camTime_ = world_->simTime;
            }
            dquat q = camCorot_ ? b.orientation(world_->simTime) : dquat(1, 0, 0, 0);
            cam_.pos = sys->bodyPos(bi) + q * camLocalPos_;
            cam_.orient = glm::normalize(q * camLocalRot_);
        } else camFrameId_ = 0;
    }
    applyMouseLook();

    updateTravel(dt);
    computeScaleDistance();

    ImGuiIO& io = ImGui::GetIO();
    const bool* keys = SDL_GetKeyboardState(nullptr);
    dvec3 move(0);
    double roll = 0;
    if (!io.WantTextInput && !inSystemView() && !travel_.active) {
        if (keys[SDL_SCANCODE_W]) move.z -= 1;
        if (keys[SDL_SCANCODE_S]) move.z += 1;
        if (keys[SDL_SCANCODE_A]) move.x -= 1;
        if (keys[SDL_SCANCODE_D]) move.x += 1;
        if (keys[SDL_SCANCODE_R]) move.y += 1;
        if (keys[SDL_SCANCODE_F]) move.y -= 1;
        if (keys[SDL_SCANCODE_Q]) roll += 1;
        if (keys[SDL_SCANCODE_E]) roll -= 1;
    }
    if (scriptMoveFrames_ > 0 && !travel_.active) {
        // Scripted movement keys (script command "fly"), for testing without input injection.
        move += scriptMove_;
        scriptMoveFrames_--;
    }
    const double speed = speed_; // (whatever is near, whatever is held: only the wheel changes it)
    currentSpeed_ = speed;
    dvec3 target = glm::length2(move) > 0 ? cam_.orient * (glm::normalize(move) * speed) : dvec3(0);
    double k = 1.0 - std::exp(-dt * 6.0);
    cam_.vel += (target - cam_.vel) * k;
    if (glm::length2(move) == 0 && glm::length(cam_.vel) < speed * 0.01) cam_.vel = dvec3(0);
    // However fast, one does not fly through a world: where the way meets one, it ends.
    dvec3 step = cam_.vel * dt;
    if (sys && glm::length2(step) > 0.0) {
        const double far = glm::length(step);
        const dvec3 dir = step / far;
        double way = far;
        for (size_t i = 0; i < sys->bodies.size(); i++) {
            const Body& b = sys->bodies[i];
            if (!b.alive || (b.type == BodyType::Star && !isCompactBody(b))) continue;
            double R = b.radius;
            if (isCompactBody(b)) R = std::max(R, 2.35 * compact::gravRadius(b.mass));
            else if (isGiant(b.type)) R += giants::lowest(b);
            const dvec3 to = sys->bodyPos((int)i) - cam_.pos;
            const double along = glm::dot(to, dir), off2 = glm::length2(to) - along * along;
            if (along <= 0.0 || off2 >= R * R || glm::length2(to) <= R * R) continue;
            way = std::min(way, std::max(along - std::sqrt(R * R - off2), 0.0));
        }
        step = dir * way;
    }
    cam_.pos += step;
    if (roll != 0) cam_.orient = glm::normalize(cam_.orient * glm::angleAxis(roll * dt * 1.2, dvec3(0, 0, 1)));

    // Stay above the terrain.
    if (sys) {
        for (size_t i = 0; i < sys->bodies.size(); i++) {
            const Body& b = sys->bodies[i];
            if (b.alive && isCompactBody(b)) {
                // Nothing can hover closer: outside the ergosphere, or above the surface.
                dvec3 rel = cam_.pos - sys->bodyPos((int)i);
                double r = glm::length(rel), M = compact::gravRadius(b.mass);
                double minR = b.star.kind == StarKind::BlackHole ? 2.35 * M : std::max(b.radius * 1.02, 2.35 * M);
                if (r < minR) cam_.pos = sys->bodyPos((int)i) + rel / std::max(r, 1.0) * minR;
            }
            if (!b.alive || b.type == BodyType::Star) continue;
            dvec3 rel = cam_.pos - sys->bodyPos((int)i);
            double r = glm::length(rel);
            if (r > b.radius * b.reach()) continue;
            double ground = b.radius;
            if (isGiant(b.type)) ground += giants::lowest(b); // (nothing to stand on: down into the murk)
            if (isRocky(b.type) && systemRenderer_) {
                dvec3 dirBody = glm::inverse(b.orientation(world_->simTime)) * (rel / r);
                ground += systemRenderer_->surfaceHeight(*world_, (int)i, dirBody);
                ground = std::max(ground, b.radius + systemRenderer_->surfaceHeight(*world_, (int)i, dirBody));
            }
            double minR = ground + 1.8;
            if (r < minR) cam_.pos = sys->bodyPos((int)i) + rel / r * minR;
        }
    }

    updateCamFrame();
}

void App::updateCamFrame() {
    StarSystem* sys = world_->system.get();
    // Choose the reference frame: the dominant body, co-rotating when close.
    camFrameId_ = 0;
    if (sys) {
        int bi = sys->dominantBody(cam_.pos - sys->origin);
        const Body& b = sys->bodies[bi];
        double r = glm::length(cam_.pos - sys->bodyPos(bi));
        if (b.type != BodyType::Star || r < b.radius * 50.0) {
            camFrameId_ = b.id;
            camCorot_ = b.type != BodyType::Star && r < b.radius * 3.0;
            dquat q = camCorot_ ? b.orientation(world_->simTime) : dquat(1, 0, 0, 0);
            dquat qi = glm::inverse(q);
            camLocalPos_ = qi * (cam_.pos - sys->bodyPos(bi));
            camLocalRot_ = glm::normalize(qi * cam_.orient);
            camTime_ = world_->simTime;
        }
    }
}

void App::handleEvent(const SDL_Event& e) {
    // (Someone is at the controls: what the flicker command sees is not the game's doing.)
    if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_WHEEL) flicker_.touched = true;
    ImGui_ImplSDL3_ProcessEvent(&e);
    ImGuiIO& io = ImGui::GetIO();
    switch (e.type) {
    case SDL_EVENT_QUIT: running_ = false; break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        clicks_ = e.button.clicks;
        if (io.WantCaptureMouse) break;
        if ((e.button.button == SDL_BUTTON_LEFT || e.button.button == SDL_BUTTON_RIGHT) && !mouseLook_) {
            mouseLook_ = true;
            dragButton_ = e.button.button;
            mouseDragged_ = false;
            mouseDownX_ = e.button.x;
            mouseDownY_ = e.button.y;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (!mouseLook_ || e.button.button != dragButton_) break;
        if (!mouseDragged_ && e.button.button == SDL_BUTTON_LEFT) pick(e.button.x, e.button.y);
        if (!mouseDragged_ && e.button.button == SDL_BUTTON_LEFT && e.button.clicks == 2 && sel_.kind != Selection::None)
            startGoto();
        mouseLook_ = false;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (mouseLook_ && (e.motion.state & SDL_BUTTON_MASK(dragButton_))) {
            if (std::abs(e.motion.x - mouseDownX_) + std::abs(e.motion.y - mouseDownY_) > 3) mouseDragged_ = true;
            if (mouseDragged_ && !travel_.active) {
                // Accumulated here and applied after the camera is re-attached to its
                // reference frame, which would otherwise overwrite the rotation.
                // Right drag orbits the selection (not in ship mode, where it would
                // teleport the craft); left drag turns the view, dragging the sky along.
                if (dragButton_ == SDL_BUTTON_RIGHT && sel_.kind != Selection::None && !shipMode_) {
                    double k = 3.0 / std::max(height_, 1);
                    pendingOrbitX_ += e.motion.xrel * k;
                    pendingOrbitY_ += e.motion.yrel * k;
                } else {
                    double s = cam_.fovY / std::max(height_, 1);
                    pendingYaw_ += e.motion.xrel * s;
                    pendingPitch_ += e.motion.yrel * s;
                }
            }
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (io.WantCaptureMouse) break;
        if (shipMode_) thrustG_ = std::clamp(thrustG_ * std::pow(1.5, e.wheel.y), 0.01, 1e5);
        else {
            // (With Shift in big strides: it is a long way from a walk to a flight between galaxies.)
            speed_ = std::clamp(speed_ * std::pow(SDL_GetModState() & SDL_KMOD_SHIFT ? 10.0 : 1.5, e.wheel.y), 0.1, 1e7 * LY);
        }
        break;
    case SDL_EVENT_KEY_DOWN: {
        if (io.WantTextInput) break;
        SDL_Keycode k = e.key.key;
        if (k == SDLK_G) {
            startGoto();
            systemMap_.visible = false;
        } else if (k == SDLK_V) {
            systemMap_.visible = !inSystemView() && world_->system;
            if (systemMap_.visible) showUi_ = true;
        }
        else if (k == SDLK_L) showLabels_ = !showLabels_;
        else if (k == SDLK_H) {
            systemMap_.visible = false;
            gotoHome();
        }
        else if (k == SDLK_SPACE) world_->paused = !world_->paused;
        else if (k == SDLK_PERIOD) world_->timeWarp = std::min(world_->timeWarp * 10.0, 1e10);
        else if (k == SDLK_COMMA) world_->timeWarp = std::max(world_->timeWarp / 10.0, 1e-6);
        else if (k == SDLK_SLASH) world_->timeWarp = 1.0;
        else if (k == SDLK_BACKSPACE) world_->timeWarp = -world_->timeWarp;
        else if (k == SDLK_TAB) showUi_ = !showUi_;
        else if (k == SDLK_F1) showHelp_ = !showHelp_;
        else if (k == SDLK_F2) showSettings_ = !showSettings_;
        else if (k == SDLK_O && systemRenderer_) systemRenderer_->showOrbits = !systemRenderer_->showOrbits;
        else if (k == SDLK_F3 && systemRenderer_->planets()) systemRenderer_->planets()->debugMode = (systemRenderer_->planets()->debugMode + 1) % 7;
        else if (k == SDLK_C && inSystemView()) {
            if (sel_.kind == Selection::BodyK) systemMap_.focus(sel_.id);
        } else if (k == SDLK_C && sel_.kind != Selection::None) lookAt(selectionPos() - cam_.pos);
        else if (k == SDLK_N) toggleShip();
        else if (k == SDLK_K) circularize();
        else if (k == SDLK_M) {
            toggleMap();
            if (map_.visible) systemMap_.visible = false;
        }
        else if (k == SDLK_ESCAPE) {
            if (map_.visible) map_.visible = false;
            else if (systemMap_.visible) systemMap_.visible = false;
            else sel_ = Selection();
        }
        else if (k == SDLK_F5) {
            renderer_.reloadShaders();
            galaxyRenderer_.reload();
            starRenderer_.reload();
            systemRenderer_->reload();
            LOGI("shaders reloaded");
        } else if (k == SDLK_F12) {
            char buf[64];
            snprintf(buf, sizeof buf, "screenshot-%u.png", frame_);
            pendingShot_ = buf;
        } else if ((k == SDLK_Z || k == SDLK_X) && inSystemView()) systemMap_.zoom(k == SDLK_Z ? 1.25 : 0.8);
        else if (k == SDLK_Z) cam_.fovY = std::max(cam_.fovY / 1.25, 0.002);
        else if (k == SDLK_X) cam_.fovY = std::min(cam_.fovY * 1.25, 2.4);
        break;
    }
    default: break;
    }
}

void App::pick(float x, float y) {
    FrameView v = makeView();
    vec2 click((x / width_) * 2.0f - 1.0f, 1.0f - (y / height_) * 2.0f);
    vec2 pxScale(width_ * 0.5f, height_ * 0.5f);
    double bestScore = 1e300;
    Selection best;
    auto consider = [&](const dvec3& rel, double pixelRadius, double priority, auto&& make) {
        vec2 ndc;
        if (!v.project(rel, ndc)) return;
        float dpx = glm::length((ndc - click) * pxScale);
        double reach = std::max(pixelRadius, 9.0);
        if (dpx > reach) return;
        double score = dpx / reach - priority;
        if (score < bestScore) {
            bestScore = score;
            best = make();
        }
    };
    double pxAngle = 2.0 * std::tan(cam_.fovY * 0.5) / height_;
    if (world_->system) {
        StarSystem& sys = *world_->system;
        std::vector<float> shows(sys.bodies.size(), 0.0f);
        if (systemRenderer_)
            for (auto& si : systemRenderer_->screenInfo())
                if (si.index < (int)shows.size()) shows[si.index] = si.shows;
        for (size_t i = 0; i < sys.bodies.size(); i++) {
            const Body& b = sys.bodies[i];
            if (!b.alive) continue;
            dvec3 rel = sys.bodyPos((int)i) - cam_.pos;
            double pr = b.radius / glm::length(rel) / pxAngle;
            // (Of the thousands of small ones, those one can see: the brighter first.)
            const bool lively = b.type == BodyType::Comet && cometActivity(sys.irradiance(b.pos)) * b.active > 0.004;
            if (b.small && !lively && pr < 0.7 && shows[i] < 0.02f) continue;
            consider(rel, pr, !b.small ? 2.0 + (b.level == 1 ? 0.3 : 0.0) : lively || pr > 0.7 ? 1.6 : 0.6 + 0.8 * std::min(shows[i], 1.0f), [&] {
                Selection s;
                s.kind = Selection::BodyK;
                s.id = b.id;
                s.body = (int)i;
                return s;
            });
        }
    }
    if (world_->host) {
        const Galaxy& g = *world_->host;
        dvec3 camLy = g.toLocalLy(cam_.pos);
        dmat3 rot = glm::mat3_cast(g.orient);
        for (auto& sec : world_->stars.sectors())
            for (auto& s : sec->stars) {
                dvec3 relLy = s.posLy - camLy;
                double d = glm::length(relLy);
                if (d < 1e-9) continue;
                if (world_->system && world_->system->star.id == s.id) continue;
                double mag = s.absMag() + 5.0 * std::log10(d / 3.2616) ;
                if (mag > 9.0) continue;
                consider(rot * relLy * LY, 0.0, 1.0 - mag * 0.05, [&] {
                    Selection sl;
                    sl.kind = Selection::StarK;
                    sl.id = s.id;
                    sl.star = s;
                    return sl;
                });
            }
    }
    for (auto* g : world_->universe.nearby()) {
        if (world_->host && world_->host->id == g->id) continue;
        dvec3 rel = g->pos - cam_.pos;
        double pr = g->radius * LY / glm::length(rel) / pxAngle;
        consider(rel, pr, 0.5, [&] {
            Selection s;
            s.kind = Selection::GalaxyK;
            s.id = g->id;
            s.galaxy = *g;
            return s;
        });
    }
    sel_ = best;
}

FrameView App::makeView() {
    FrameView v;
    v.camPos = cam_.pos;
    v.camRot = glm::mat3_cast(cam_.orient);
    v.fovY = cam_.fovY;
    v.width = width_;
    v.height = height_;
    v.time = wallTime_;
    v.frame = frame_;
    // Near plane shrinks close to surfaces; reversed-Z keeps precision everywhere.
    v.nearPlane = std::clamp(scaleDist_ * 0.01, 0.02, 1e7);
    return v;
}

static std::string formatDistance(double m) {
    char buf[64];
    double am = std::abs(m);
    if (am < 1e3) snprintf(buf, sizeof buf, "%.1f m", m);
    else if (am < 1e8) snprintf(buf, sizeof buf, "%.2f km", m / 1e3);
    else if (am < 0.05 * LY) snprintf(buf, sizeof buf, "%.3f AU", m / AU);
    else if (am < 1e6 * LY) snprintf(buf, sizeof buf, "%.2f ly", m / LY);
    else snprintf(buf, sizeof buf, "%.3f Mly", m / LY / 1e6);
    return buf;
}

static std::string formatTime(double t) {
    char buf[96];
    double years = std::floor(t / YEAR);
    double rem = t - years * YEAR;
    int day = (int)(rem / DAY);
    rem -= day * DAY;
    int h = (int)(rem / 3600), mi = (int)((rem - h * 3600) / 60), s = (int)(rem - h * 3600 - mi * 60);
    snprintf(buf, sizeof buf, "Year %.0f, day %d, %02d:%02d:%02d", years + 1, day + 1, h, mi, s);
    return buf;
}

static std::string formatWarp(double w) {
    char buf[32];
    if (std::abs(w) >= 1000) snprintf(buf, sizeof buf, "%.0e x", w);
    else snprintf(buf, sizeof buf, "%g x", w);
    return buf;
}

void App::drawLabels(const FrameView& v) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    auto label = [&](const dvec3& rel, float pr, const std::string& text, ImU32 col) {
        vec2 ndc;
        if (!v.project(rel, ndc)) return;
        if (std::abs(ndc.x) > 1.05f || std::abs(ndc.y) > 1.05f) return;
        float x = (ndc.x * 0.5f + 0.5f) * width_, y = (0.5f - ndc.y * 0.5f) * height_;
        float off = std::max(pr * 0.7071f, 4.0f) + 3.0f;
        dl->AddText(ImVec2(x + off + 1, y + off + 1), IM_COL32(0, 0, 0, 160), text.c_str());
        dl->AddText(ImVec2(x + off, y + off), col, text.c_str());
    };
    if (world_->system && systemRenderer_) {
        StarSystem& sys = *world_->system;
        std::vector<const BodyScreenInfo*> large; // those that may hide others
        for (auto& o : systemRenderer_->screenInfo())
            if (o.pixelRadius >= 20.0f) large.push_back(&o);
        for (auto& si : systemRenderer_->screenInfo()) {
            const Body& b = sys.bodies[si.index];
            if (!si.visible) continue;
            bool show = b.level <= 1;
            if (b.small) {
                // Comets show themselves; the rest only from near by.
                bool lively = b.type == BodyType::Comet && cometActivity(sys.irradiance(b.pos)) > 0.004;
                show = lively || si.distance < std::max(b.radius * 4e4, 3e8);
            } else if (b.level == 2) {
                double dp = glm::length(sys.bodyPos(b.parent) - cam_.pos);
                show = dp < sys.bodies[b.parent].radius * 400.0;
            }
            show &= showLabels_;
            if (si.pixelRadius > height_ * 0.6f) show = false;
            // Behind the ground (or another body in front of it)?
            dvec3 to = sys.bodyPos(si.index) - cam_.pos;
            double toLen = glm::length(to);
            for (const BodyScreenInfo* at : large) {
                const BodyScreenInfo& o = *at;
                if (o.index == si.index || o.distance > toLen) continue;
                dvec3 c = sys.bodyPos(o.index) - cam_.pos;
                double along = glm::dot(c, to) / toLen, rr = sys.bodies[o.index].radius * 0.999;
                if (along > 0.0 && glm::length2(c) - along * along < rr * rr) show = false;
            }
            if (sel_.kind == Selection::BodyK && sel_.id == b.id && (showLabels_ || si.pixelRadius < 6.0f)) show = true;
            if (!show) continue;
            ImU32 col = b.type == BodyType::Star ? IM_COL32(255, 230, 160, 230) : b.type == BodyType::Comet ? IM_COL32(150, 235, 215, 210) : b.small ? IM_COL32(205, 190, 165, 190) : (b.level == 1 ? IM_COL32(170, 210, 255, 220) : IM_COL32(200, 200, 200, 200));
            if (sel_.kind == Selection::BodyK && sel_.id == b.id) col = IM_COL32(255, 220, 80, 255);
            label(selectionPosFor(si.index) - cam_.pos, si.pixelRadius, b.name, col);
        }
    }
    if (sel_.kind == Selection::StarK || sel_.kind == Selection::GalaxyK) {
        std::string name = sel_.kind == Selection::StarK ? sel_.star.name() : sel_.galaxy.name;
        label(selectionPos() - cam_.pos, 0.0f, name, IM_COL32(255, 220, 80, 255));
        // Selection marker
        vec2 ndc;
        if (v.project(selectionPos() - cam_.pos, ndc)) {
            float x = (ndc.x * 0.5f + 0.5f) * width_, y = (0.5f - ndc.y * 0.5f) * height_;
            dl->AddCircle(ImVec2(x, y), 9.0f, IM_COL32(255, 220, 80, 200), 24, 1.5f);
        }
    }
}

BigPos App::selectionPosFor(int bodyIndex) const { return world_->system->bodyPos(bodyIndex); }

void App::toggleShip() {
    if (!world_->system) {
        shipMode_ = false;
        return;
    }
    shipMode_ = !shipMode_;
    travel_.active = false;
    landed_ = false;
    if (shipMode_) {
        // Start co-moving with the dominant body (plus its surface rotation when close).
        StarSystem& sys = *world_->system;
        int bi = sys.dominantBody(cam_.pos - sys.origin);
        const Body& b = sys.bodies[bi];
        dvec3 rel = cam_.pos - sys.bodyPos(bi);
        dvec3 omega = b.spinAxis * (units::TAU / b.rotPeriod);
        cam_.vel = b.vel + (camCorot_ ? glm::cross(omega, rel) : dvec3(0));
    } else {
        cam_.vel = dvec3(0);
    }
}

void App::circularize() {
    if (!world_->system) return;
    StarSystem& sys = *world_->system;
    int bi = sys.dominantBody(cam_.pos - sys.origin);
    const Body& b = sys.bodies[bi];
    dvec3 r = cam_.pos - sys.bodyPos(bi);
    double d = glm::length(r);
    dvec3 up = r / d;
    // Prograde direction: along the body's rotation if possible.
    dvec3 dir = glm::cross(b.spinAxis, up);
    if (glm::length2(dir) < 1e-6) dir = glm::cross(dvec3(0, 0, 1), up);
    dir = glm::normalize(dir);
    double v = std::sqrt(b.gm() / d);
    cam_.vel = b.vel + dir * v;
    landed_ = false;
    shipMode_ = true;
}

void App::updateShip(double dt) {
    StarSystem& sys = *world_->system;
    double simDt = world_->paused ? 0.0 : dt * world_->timeWarp;
    ImGuiIO& io = ImGui::GetIO();
    const bool* keys = SDL_GetKeyboardState(nullptr);
    dvec3 thrust(0);
    double roll = 0;
    if (!io.WantTextInput && !inSystemView()) {
        if (keys[SDL_SCANCODE_W]) thrust.z -= 1;
        if (keys[SDL_SCANCODE_S]) thrust.z += 1;
        if (keys[SDL_SCANCODE_A]) thrust.x -= 1;
        if (keys[SDL_SCANCODE_D]) thrust.x += 1;
        if (keys[SDL_SCANCODE_R]) thrust.y += 1;
        if (keys[SDL_SCANCODE_F]) thrust.y -= 1;
        if (keys[SDL_SCANCODE_Q]) roll += 1;
        if (keys[SDL_SCANCODE_E]) roll -= 1;
    }
    if (roll != 0) cam_.orient = glm::normalize(cam_.orient * glm::angleAxis(roll * dt * 1.2, dvec3(0, 0, 1)));
    dvec3 aThrust = glm::length2(thrust) > 0 ? cam_.orient * glm::normalize(thrust) * (thrustG_ * 9.80665) : dvec3(0);
    // Thrust is applied in real time even when the simulation is paused or warped.
    double thrustDt = world_->paused ? dt : simDt;

    if (landed_ && landedBody_ >= 0 && landedBody_ < (int)sys.bodies.size() && sys.bodies[landedBody_].alive) {
        const Body& b = sys.bodies[landedBody_];
        dquat q = b.orientation(world_->simTime);
        cam_.pos = sys.bodyPos(landedBody_) + q * landedLocal_;
        dvec3 omega = b.spinAxis * (units::TAU / b.rotPeriod);
        cam_.vel = b.vel + glm::cross(omega, q * landedLocal_);
        // Take off when thrusting away from the ground.
        dvec3 up = glm::normalize(q * landedLocal_);
        if (glm::dot(aThrust, up) > 0) landed_ = false;
        else return;
    }

    // Sub-step so close orbits stay accurate.
    // (All that is heavy pulls, and of the small ones what is close by.)
    std::vector<int> pulls = sys.heavy();
    for (size_t i = 0; i < sys.bodies.size(); i++)
        if (const Body& b = sys.bodies[i]; b.alive && b.small && glm::length(cam_.pos - sys.bodyPos((int)i)) < b.radius * 1e3) pulls.push_back((int)i);
    double hmax = 1e9;
    for (int i : pulls) {
        const Body& b = sys.bodies[i];
        double r = glm::length(cam_.pos - (sys.origin + b.pos));
        hmax = std::min(hmax, 0.003 * std::sqrt(r * r * r / b.gm()));
    }
    double total = std::max(simDt, thrustDt);
    int n = (int)std::clamp(std::ceil(total / std::max(hmax, 1e-3)), 1.0, 3000.0);
    double h = total / n;
    for (int k = 0; k < n; k++) {
        dvec3 a = aThrust * (thrustDt / total);
        for (int i : pulls) {
            const Body& b = sys.bodies[i];
            dvec3 d = (sys.origin + b.pos) - cam_.pos;
            double r2 = glm::dot(d, d);
            a += d * (b.gm() / (r2 * std::sqrt(r2)));
        }
        cam_.vel += a * h;
        cam_.pos += cam_.vel * h;
    }
    // Ground contact: land on the surface (or stop at the cloud tops of giants).
    for (size_t i = 0; i < sys.bodies.size(); i++) {
        const Body& b = sys.bodies[i];
        if (!b.alive) continue;
        dvec3 rel = cam_.pos - sys.bodyPos((int)i);
        double r = glm::length(rel);
        if (r > b.radius * b.reach()) continue;
        if (isGiant(b.type)) {
            // No ground: one sinks into the murk until the air is as dense as the ship.
            const double least = b.radius + giants::lowest(b);
            if (r < least) {
                cam_.pos = sys.bodyPos((int)i) + rel / r * least;
                cam_.vel = b.vel;
            }
            continue;
        }
        dquat q = b.orientation(world_->simTime);
        dvec3 dirB = glm::inverse(q) * (rel / r);
        double ground = b.radius + (isRocky(b.type) ? systemRenderer_->surfaceHeight(*world_, (int)i, dirB) : 0.0) + 2.0;
        if (r < ground) {
            landed_ = true;
            landedBody_ = (int)i;
            landedLocal_ = dirB * ground;
            cam_.pos = sys.bodyPos((int)i) + q * landedLocal_;
            LOGI("touchdown on %s", b.name.c_str());
        }
    }
    computeScaleDistance();
}

void App::drawUi() {
    if (!showUi_) return;
    FrameView v = makeView();
    drawLabels(v);

    // Status overlay
    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.45f);
    ImGui::Begin("##status", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::Text("Seed: %s", opt_.seed.c_str());
    if (world_->host) ImGui::Text("%s (%s)", world_->host->name.c_str(), galaxyTypeName(world_->host->type));
    else ImGui::TextUnformatted("Intergalactic space");
    if (world_->system) {
        StarSystem& sys = *world_->system;
        ImGui::Text("System: %s (%d bodies, %d small ones)", sys.star.name().c_str(), (int)sys.heavy().size(), sys.smallCount());
        if (camFrameId_) {
            int bi = sys.findById(camFrameId_);
            if (bi >= 0) {
                const Body& b = sys.bodies[bi];
                double alt = glm::length(cam_.pos - sys.bodyPos(bi)) - b.radius;
                if (isRocky(b.type) && alt < b.radius * 0.5) {
                    dvec3 dirBody = glm::inverse(b.orientation(world_->simTime)) * glm::normalize(cam_.pos - sys.bodyPos(bi));
                    alt -= systemRenderer_->surfaceHeight(*world_, bi, dirBody);
                }
                if (isGiant(b.type) && alt < 12.0 * giants::cloudUnit(b)) {
                    // Heights count from where the pressure is 1 bar. It is an adiabat below, and hardly warmer above.
                    const double H = b.atm.scaleHeightR, u = giants::cloudUnit(b), bar = std::exp(-alt / H), T = b.temperature * std::max(std::pow(bar, 0.3), 0.75);
                    ImGui::Text("In the sky of %s, %s %s the 1 bar level%s", b.name.c_str(), formatDistance(std::abs(alt)).c_str(), alt < 0 ? "below" : "above", shipMode_ ? "" : ", drifting with the wind");
                    ImGui::Text("Pressure %.3g bar, %.0f K. %s", bar, T, alt < -2.7 * u ? "Inside the lower clouds" : alt < -0.95 * u ? "Between the cloud decks" : alt < 0.45 * u ? "Among the upper clouds" : "Above the clouds");
                    std::vector<giants::Cell> cells;
                    const dvec3 dirB = glm::inverse(b.orientation(world_->simTime)) * glm::normalize(cam_.pos - sys.bodyPos(bi));
                    giants::cells(b, world_->simTime, dirB, 1500000.0, cells);
                    if (!cells.empty()) {
                        const giants::Cell& c = cells[0];
                        const dvec3 e = glm::normalize(glm::cross(dvec3(0, 0, 1), dirB)), n = glm::cross(dirB, e), to = c.dir - dirB;
                        static const char* way[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
                        ImGui::Text("Thunderstorm, %s, %s to the %s", c.age < 0.32 ? "growing" : c.age < 0.68 ? "mature" : "fading", formatDistance(glm::length(to) * b.radius).c_str(),
                                    way[(int)std::lround(std::atan2(glm::dot(to, e), glm::dot(to, n)) / (PI / 4.0) + 8.0) % 8]);
                    }
                } else ImGui::Text("Near %s, altitude %s%s", b.name.c_str(), formatDistance(alt).c_str(), camCorot_ ? " (surface frame)" : "");
                const auto& wx = systemRenderer_->planets()->localWeather();
                if (wx.body == b.id) {
                    static const char* compass[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
                    // Drizzle from low sheets, steady rain from thick ones, showers from tall clouds.
                    bool tall = wx.w.y > 0.6f;
                    const char* sky = wx.fog > 0.35 && wx.w.w < 0.5f ? "fog"
                                      : wx.w.w > 0.5f ? "thunderstorm"
                                      : wx.w.z > 0.35f ? (wx.snow ? (tall ? "snow showers" : "snow") : tall ? "heavy showers" : "rain")
                                      : wx.w.z > 0.08f ? (wx.snow ? "light snow" : tall ? "showers" : wx.w.y < 0.3f ? "drizzle" : "light rain")
                                      : wx.w.x > 0.75f ? "overcast"
                                      : wx.w.x > 0.3f  ? "cloudy"
                                                       : "clear";
                    if (b.type == BodyType::Desert)
                        sky = wx.w.z > 0.6f ? "dust storm" : wx.w.z > 0.25f ? "blowing dust" : wx.w.x > 0.3f || wx.high.x > 0.4f ? "thin cloud" : "clear";
                    const char* fluid = b.type == BodyType::Titan && wx.w.z > 0.08f && !wx.snow ? "methane " : "";
                    ImGui::Text("Weather: %s%s, %.0f C, wind %.0f m/s from %s", fluid, sky, wx.groundTempC, wx.windSpeed,
                                compass[(int)std::lround(wx.windFromDeg / 45.0) % 8]);
                    if (b.surf.liquid == 1 && b.type != BodyType::Desert) {
                        std::string water = wx.water > -1e8 ? wx.waterC <= (wx.water > 1.0 ? 0.3 : -1.5) ? ", ice on the water" : ", water " + std::to_string((int)std::lround(wx.waterC)) + " C" : "";
                        ImGui::Text("Humidity %.0f%%%s", wx.humidity * 100.0, water.c_str());
                        // Where the air comes from, when it matters.
                        const char* why = wx.sink > 500.0 && wx.humidity < 0.55 ? "Foehn: air sinking off the mountains, warm and dry"
                                          : wx.lift > 400.0 && wx.w.x > 0.45f  ? (wx.snow ? "Air rising over the mountains: cloud and snow" : "Air rising over the mountains: cloud and rain")
                                          : wx.heat > 0.9 && wx.w.x > 0.3f     ? "Cold air over warmer water: showers"
                                          : wx.chill > 0.9 && wx.w.x > 0.3f    ? "Warm air over cold water: low cloud and fog"
                                                                               : nullptr;
                        if (why) ImGui::TextColored(ImVec4(0.7f, 0.85f, 1.0f, 1.0f), "%s", why);
                    }
                    if (const weather::Season* se = systemRenderer_->planets()->season(b.id); se && se->tilt > 0.03 && se->year > 0) {
                        dvec3 camB = glm::normalize(glm::inverse(b.orientation(world_->simTime)) * (cam_.pos - sys.bodyPos(bi)));
                        double ph = std::fmod(se->phase + (camB.z < 0 ? 0.5 : 0.0), 1.0) * 4.0;
                        static const char* names4[4] = {"spring", "summer", "autumn", "winter"};
                        double part = ph - std::floor(ph);
                        ImGui::Text("Season: %s%s, %+.0f C (year of %.0f days)", part < 0.33 ? "early " : part > 0.67 ? "late " : "", names4[(int)ph % 4],
                                    se->at(std::asin(camB.z)).x, se->year / 86400.0);
                    }
                    std::string names = systemRenderer_->planets()->cloudNames(b);
                    if (!names.empty()) ImGui::Text("Clouds: %s", names.c_str());
                    if (wx.hail > 0.05f) ImGui::Text("Hail, stones of %.0f mm", wx.hailMm);
                    {
                        // The nearest thunderstorms, and how far through their life they are.
                        dvec3 camB = glm::normalize(glm::inverse(b.orientation(world_->simTime)) * (cam_.pos - sys.bodyPos(bi)));
                        dvec3 north = glm::normalize(dvec3(0, 0, 1) - camB * camB.z), east = glm::cross(north, camB);
                        int shown = 0;
                        for (auto& s : systemRenderer_->planets()->storms()) {
                            if (!s.anvil || shown == 3) continue;
                            dvec3 d = s.at(world_->simTime, b.radius) - camB;
                            double far = glm::length(d) * b.radius;
                            if (far > 120000.0) break;
                            double az = std::fmod(std::atan2(glm::dot(d, east), glm::dot(d, north)) * 180.0 / PI + 360.0, 360.0);
                            ImGui::Text("%s, %s, %.0f km to the %s", b.type == BodyType::Titan ? "Methane storm" : "Thunderstorm", s.stage(world_->simTime), far / 1000.0, compass[(int)std::lround(az / 45.0) % 8]);
                            shown++;
                        }
                    }
                    const char* what[] = {"", "Tornado", "Waterspout", "Dust devil"};
                    for (auto& t : systemRenderer_->planets()->twisters()) {
                        if (t.distance > 60000.0 || t.grow < 0.05) continue;
                        // Which way, from the camera.
                        dvec3 camB = glm::normalize(glm::inverse(b.orientation(world_->simTime)) * (cam_.pos - sys.bodyPos(bi)));
                        dvec3 north = glm::normalize(dvec3(0, 0, 1) - camB * camB.z), east = glm::cross(north, camB), d = t.dirB - camB;
                        double az = std::fmod(std::atan2(glm::dot(d, east), glm::dot(d, north)) * 180.0 / PI + 360.0, 360.0);
                        if (t.kind == weather::Vortex::DustDevil)
                            ImGui::Text("Dust devil %s to the %s", formatDistance(t.distance).c_str(), compass[(int)std::lround(az / 45.0) % 8]);
                        else
                            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "%s EF%d, winds %.0f km/h, %s to the %s", what[(int)t.kind], (int)std::min(t.ef, 5.0),
                                               t.wind * 3.6, formatDistance(t.distance).c_str(), compass[(int)std::lround(az / 45.0) % 8]);
                    }
                    if (wx.spoutPerHour > 0.01) ImGui::Text("Waterspouts possible: %.0f%% an hour nearby", std::max(wx.spoutPerHour * 100.0, 1.0));
                    if (wx.tornadoPerHour > 0.004)
                        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Tornado risk %s: %.0f%% an hour nearby",
                                           wx.tornadoPerHour > 0.25 ? "high" : wx.tornadoPerHour > 0.08 ? "moderate" : "low", std::max(wx.tornadoPerHour * 100.0, 1.0));
                }
            }
        }
    }
    if (shipMode_ && world_->system) {
        StarSystem& sys = *world_->system;
        int bi = sys.dominantBody(cam_.pos - sys.origin);
        const Body& b = sys.bodies[bi];
        dvec3 r = cam_.pos - sys.bodyPos(bi), vrel = cam_.vel - b.vel;
        double mu = b.gm();
        double rl = glm::length(r), vl = glm::length(vrel);
        double energy = vl * vl * 0.5 - mu / rl;
        ImGui::TextColored(ImVec4(0.5f, 1.0f, 0.6f, 1.0f), "SHIP MODE (N)  thrust %.3g g (wheel), K = circular orbit%s", thrustG_, landed_ ? "  [LANDED]" : "");
        ImGui::Text("Relative to %s: speed %s/s, altitude %s", b.name.c_str(), formatDistance(vl).c_str(), formatDistance(rl - b.radius).c_str());
        if (energy < 0) {
            dvec3 hv = glm::cross(r, vrel);
            double a = -mu / (2.0 * energy);
            double e = std::sqrt(std::max(0.0, 1.0 + 2.0 * energy * glm::dot(hv, hv) / (mu * mu)));
            ImGui::Text("Orbit: periapsis %s, apoapsis %s", formatDistance(a * (1 - e) - b.radius).c_str(), formatDistance(a * (1 + e) - b.radius).c_str());
        } else ImGui::TextUnformatted("Escape trajectory");
    } else
        ImGui::Text("Speed: %s/s  (wheel to change)", formatDistance(currentSpeed_).c_str());
    ImGui::Text("%s   warp %s%s", formatTime(world_->simTime).c_str(), formatWarp(world_->timeWarp).c_str(), world_->paused ? "  [PAUSED]" : "");
    if (world_->system && world_->system->lastSteps >= 4000) ImGui::TextColored(ImVec4(1, 0.6f, 0.3f, 1), "N-body integrator at capacity: time runs slower than requested");
    ImGui::Text("%.0f fps (%.1f ms)  stars %zu  F1 help, F2 settings", fps_, frameMs_, world_->stars.starCount());
    if (auto* pr = systemRenderer_->planets())
        if (world_->system && (pr->lastDrawn > 0 || pr->pendingMacros() > 0))
            ImGui::TextDisabled("terrain: %d chunks drawn, %d generated, pool %d/%d%s", pr->lastDrawn, pr->lastGenerated, pr->poolUsed(), PlanetRenderer::poolSize(),
                                pr->pendingMacros() ? ", generating planet..." : "");
    ImGui::End();

    // Selection panel
    if (sel_.kind != Selection::None) {
        ImGui::SetNextWindowPos(ImVec2((float)width_ - 10, 10), ImGuiCond_Always, ImVec2(1, 0));
        ImGui::SetNextWindowBgAlpha(0.6f);
        ImGui::Begin("##selection", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                                  ImGuiWindowFlags_NoFocusOnAppearing);
        double dist = glm::length(selectionPos() - cam_.pos);
        if (sel_.kind == Selection::GalaxyK) {
            const Galaxy& g = sel_.galaxy;
            ImGui::TextColored(ImVec4(1, 0.86f, 0.4f, 1), "%s", g.name.c_str());
            ImGui::Text("%s", galaxyTypeName(g.type));
            ImGui::Text("Radius: %.0f ly", g.radius);
            if (g.type == GalaxyType::Spiral || g.type == GalaxyType::Barred) ImGui::Text("Spiral arms: %d", g.arms);
            ImGui::Text("Luminosity: %.2e L_sun", g.luminosity);
        } else if (sel_.kind == Selection::StarK) {
            const StarDesc& s = sel_.star;
            ImGui::TextColored(ImVec4(1, 0.86f, 0.4f, 1), "%s", s.name().c_str());
            ImGui::Text("%s, class %s", starKindName(s.kind), s.spectralClass().c_str());
            ImGui::Text("Mass %.3g M_sun, radius %.3g R_sun", s.mass, s.radius);
            ImGui::Text("Luminosity %.3g L_sun, %.0f K", s.lum, s.temp);
            ImGui::Text("Absolute magnitude %.2f", s.absMag());
        } else if (sel_.kind == Selection::BodyK && world_->system) {
            int i = world_->system->findById(sel_.id);
            if (i >= 0) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                ImGui::TextColored(ImVec4(1, 0.86f, 0.4f, 1), "%s", b.name.c_str());
                ImGui::Text("%s", b.type == BodyType::Star ? starKindName(b.star.kind) : kindName(b));
                ImGui::TextWrapped("%s", bodyTypeDescription(b));
                ImGui::Separator();
                if (isCompactBody(b)) {
                    bool bh = b.star.kind == StarKind::BlackHole;
                    double M = compact::gravRadius(b.mass), D = glm::length(sys.bodyPos(i) - cam_.pos);
                    ImGui::Text("Mass %.4g M_sun", b.mass / M_SUN);
                    if (bh) {
                        ImGui::Text("Spin %.3f of the maximum", b.spin);
                        ImGui::Text("Horizon radius %s", formatDistance(compact::horizon(b.spin) * M).c_str());
                        ImGui::Text("Innermost stable orbit %s", formatDistance(compact::isco(b.spin) * M).c_str());
                    } else {
                        ImGui::Text("Radius %.1f km, surface %.2g K", b.radius / 1e3, b.temperature);
                        if (b.rotPeriod < 0.1) ImGui::Text("Spins %.0f times a second", 1.0 / b.rotPeriod);
                        else ImGui::Text("Spin period %.2f s", b.rotPeriod);
                        ImGui::Text("Surface gravity %.2g g", b.gm() / (b.radius * b.radius) / std::sqrt(1.0 - 2.0 * M / b.radius) / 9.80665);
                    }
                    if (b.diskOuter > 0) {
                        double Tm = 0;
                        for (int k = 1; k < 60; k++) Tm = std::max(Tm, compact::diskTemperature(b.diskInner / M * (1.0 + 0.05 * k), bh ? b.spin : 0.0, b.mass, b.mdot));
                        ImGui::Text("Accretion disk to %s, up to %.2g K", formatDistance(b.diskOuter).c_str(), Tm);
                        ImGui::Text("Accreting at %.2g of the Eddington limit", b.eddington);
                    } else ImGui::TextUnformatted("Not accreting");
                    if (D / M < 1e4) {
                        ImGui::Text("You hover at %.1f GM/c2", D / M);
                        ImGui::Text("Your clock runs at %.1f%%", 100.0 * std::sqrt(std::max(1.0 - 2.0 * M / D, 0.0)));
                    }
                } else if (b.type == BodyType::Star) {
                    ImGui::Text("Class %s, %.0f K", b.star.spectralClass().c_str(), b.temperature);
                    ImGui::Text("Mass %.3g M_sun, radius %.3g R_sun", b.mass / M_SUN, b.radius / R_SUN);
                    ImGui::Text("Luminosity %.3g L_sun", b.luminosity / L_SUN);
                } else if (b.small) {
                    dvec3 ax = dvec3(b.shapeAxes) * (2.0 * b.radius / 1e3);
                    if (b.lobe > 0) ImGui::Text("%.3g km across, two lobes", 2.0 * b.radius / 1e3 * 1.5);
                    else ImGui::Text("%.3g x %.3g x %.3g km", ax.x, ax.y, ax.z);
                    ImGui::TextUnformatted(b.stuff.c_str());
                    if (!b.group.empty()) ImGui::TextUnformatted(b.group.c_str());
                    double g = b.gm() / (b.radius * b.radius), vEsc = std::sqrt(2.0 * b.gm() / b.radius);
                    ImGui::Text("Surface gravity %.2g g", g / 9.80665);
                    ImGui::Text("Escape velocity %.3g m/s%s", vEsc, vEsc < 6.0 ? " (a jump would do)" : "");
                    ImGui::Text("Sunlit ground %.0f K", 1.3 * 278.6 * std::pow(sys.irradiance(b.pos) / 1361.0, 0.25));
                    ImGui::Text("%s once in %.1f h", b.tumblePeriod != 0 ? "Tumbles, turning" : "Turns", std::abs(b.rotPeriod) / 3600.0);
                    if (b.type == BodyType::Comet) {
                        double act = cometActivity(sys.irradiance(b.pos)), dSun = glm::length(b.pos - sys.bodies[0].pos);
                        ImGui::Text("%s from the star, %s", formatDistance(dSun).c_str(), glm::dot(b.pos - sys.bodies[0].pos, b.vel - sys.bodies[0].vel) < 0 ? "coming in" : "going out");
                        ImGui::TextUnformatted(act > 0.5 ? "Very active: long tails" : act > 0.05 ? "Active" : act > 0.002 ? "Waking up: faint coma" : "Asleep: too cold for its ice to boil off");
                    }
                } else {
                    if (b.mass > 0.1 * M_JUPITER) ImGui::Text("Mass %.3g M_jup, radius %.3g R_jup", b.mass / M_JUPITER, b.radius / R_JUPITER);
                    else ImGui::Text("Mass %.3g M_earth, radius %.0f km", b.mass / M_EARTH, b.radius / 1e3);
                    ImGui::Text("Surface gravity %.2f g", b.gm() / (b.radius * b.radius) / 9.80665);
                    ImGui::Text("Mean temperature %.0f K (%.0f C)", b.temperature, b.temperature - 273.15);
                    if (b.atm.present) ImGui::Text("Atmosphere %.3g bar", b.atm.pressure);
                    else ImGui::TextUnformatted("No atmosphere");
                    if (isRocky(b.type) && b.surf.liquid && b.surf.waterFraction > 0)
                        ImGui::Text("%s cover %.0f%%", b.surf.liquid == 1 ? "Ocean" : b.surf.liquid == 2 ? "Hydrocarbon seas" : "Lava seas",
                                    b.surf.waterFraction * 100.0);
                    if (b.surf.life) ImGui::TextColored(ImVec4(0.5f, 1, 0.5f, 1), "Life: vegetation");
                    ImGui::Text("Day length %.2f h%s", std::abs(b.rotPeriod) / 3600.0, b.tidallyLocked ? " (tidally locked)" : "");
                    if (b.rings) ImGui::TextUnformatted("Has a ring system");
                }
                double a, e;
                dvec3 peri, nrm;
                if (b.level > 0 || i > 0) {
                    if (sys.osculating(i, a, e, peri, nrm)) {
                        double M = (b.parent >= 0 ? sys.bodies[b.parent].mass : sys.bodies[0].mass) + b.mass;
                        double P = TAU * std::sqrt(a * a * a / (G * M));
                        ImGui::Text("Orbit: a = %s, e = %.4f", formatDistance(a).c_str(), e);
                        if (P > 1000 * DAY) ImGui::Text("Period %.4g years", P / YEAR);
                        else if (P > 2 * DAY) ImGui::Text("Period %.2f days", P / DAY);
                        else ImGui::Text("Period %.2f hours", P / 3600);
                        if (!b.inStep.empty()) ImGui::TextWrapped("In step: %s", b.inStep.c_str());
                    } else ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "Unbound trajectory");
                }
                if (ImGui::CollapsingHeader("Gravity sandbox")) {
                    Body& mb = sys.bodies[i];
                    if (ImGui::Button("Mass x2")) mb.mass *= 2.0;
                    ImGui::SameLine();
                    if (ImGui::Button("Mass /2")) mb.mass *= 0.5;
                    ImGui::SameLine();
                    if (ImGui::Button("Mass x10")) mb.mass *= 10.0;
                    if (ImGui::Button("Speed +10%")) {
                        dvec3 pv = mb.parent >= 0 ? sys.bodies[mb.parent].vel : dvec3(0);
                        mb.vel = pv + (mb.vel - pv) * 1.1;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Speed -10%")) {
                        dvec3 pv = mb.parent >= 0 ? sys.bodies[mb.parent].vel : dvec3(0);
                        mb.vel = pv + (mb.vel - pv) * 0.9;
                    }
                    if (ImGui::Button("Throw a rogue planet through the system")) {
                        Body rogue;
                        rogue.name = "Rogue " + std::to_string(sys.bodies.size());
                        rogue.id = hashCombine(sys.star.id, 0xBADull + sys.bodies.size());
                        rogue.type = BodyType::Barren;
                        rogue.level = 1;
                        rogue.mass = 5.0 * M_JUPITER;
                        rogue.radius = R_JUPITER;
                        rogue.type = BodyType::GasGiant;
                        Rng rr(rogue.id);
                        rogue.surf.bandColors[0] = vec3(0.5f, 0.4f, 0.45f);
                        rogue.surf.bandColors[1] = vec3(0.35f, 0.3f, 0.35f);
                        rogue.surf.bandColors[2] = vec3(0.6f, 0.5f, 0.5f);
                        rogue.surf.bandColors[3] = vec3(0.8f, 0.7f, 0.7f);
                        rogue.surf.bandCount = 10;
                        dvec3 tgt = mb.pos;
                        dvec3 from = glm::normalize(dvec3(rr.normal(), rr.normal(), rr.normal()));
                        double D = std::max(glm::length(mb.pos - sys.bodies[0].pos) * 3.0, 5.0 * AU);
                        rogue.pos = sys.bodies[0].pos + from * D;
                        double vEsc = std::sqrt(2.0 * sys.bodies[0].gm() / D);
                        rogue.vel = glm::normalize(tgt - rogue.pos) * vEsc * 1.3;
                        rogue.parent = -1;
                        rogue.albedo = 0.3;
                        rogue.axisFrame = dquat(1, 0, 0, 0);
                        rogue.rotPeriod = 36000;
                        sys.addBody(rogue);
                    }
                    ImGui::TextDisabled("Bodies evolve under mutual gravity; collisions merge.");
                }
            }
        }
        ImGui::Separator();
        ImGui::Text("Distance: %s", formatDistance(dist).c_str());
        if (ImGui::Button("Go to (G)")) startGoto();
        ImGui::SameLine();
        if (ImGui::Button("Center (C)")) lookAt(selectionPos() - cam_.pos);
        if (sel_.kind == Selection::BodyK && world_->system)
            if (int i = world_->system->findById(sel_.id); i >= 0 && WorldMap::mappable(world_->system->bodies[i])) {
                ImGui::SameLine();
                if (ImGui::Button("Map (M)")) toggleMap();
            }
        ImGui::End();
    }

    // System browser
    if (world_->system) {
        ImGui::SetNextWindowPos(ImVec2(10, (float)height_ - 10), ImGuiCond_Once, ImVec2(0, 1));
        ImGui::SetNextWindowSize(ImVec2(300, 260), ImGuiCond_Once);
        ImGui::SetNextWindowBgAlpha(0.55f);
        if (ImGui::Begin("System")) {
            if (ImGui::Button("System view (V)")) systemMap_.visible = true;
            drawBodyList();
        }
        ImGui::End();
    }

    // Time controls
    ImGui::SetNextWindowPos(ImVec2((float)width_ * 0.5f, (float)height_ - 10), ImGuiCond_Always, ImVec2(0.5f, 1));
    ImGui::SetNextWindowBgAlpha(0.5f);
    ImGui::Begin("##time", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    if (ImGui::Button("<<")) world_->timeWarp = std::max(world_->timeWarp / 10.0, 1e-6);
    ImGui::SameLine();
    if (ImGui::Button(world_->paused ? " Play " : "Pause")) world_->paused = !world_->paused;
    ImGui::SameLine();
    if (ImGui::Button(">>")) world_->timeWarp = std::min(world_->timeWarp * 10.0, 1e10);
    ImGui::SameLine();
    if (ImGui::Button("1x")) world_->timeWarp = 1;
    ImGui::SameLine();
    if (ImGui::Button("Reverse")) world_->timeWarp = -world_->timeWarp;
    ImGui::SameLine();
    ImGui::Text("%s", formatWarp(world_->timeWarp).c_str());
    ImGui::End();

    if (showSettings_) {
        ImGui::SetNextWindowSize(ImVec2(380, 0), ImGuiCond_Once);
        ImGui::Begin("Settings", &showSettings_);
        ImGui::InputText("Seed", seedBuf_, sizeof seedBuf_);
        ImGui::SameLine();
        if (ImGui::Button("Generate")) setSeed(seedBuf_);
        ImGui::TextDisabled("Any text or number; the whole universe derives from it.");
        ImGui::Separator();
        ImGui::Checkbox("Auto exposure", &renderer_.autoExposure);
        ImGui::SliderFloat("Exposure bias (EV)", &renderer_.evBias, -6, 6);
        ImGui::SliderFloat("Star brightness", &starBrightness_, 0.0f, 3.0f);
        ImGui::SliderFloat("Galaxy brightness", &galaxyRenderer_.gain, 0.0f, 5.0f);
        ImGui::SliderFloat("Bloom", &renderer_.bloomStrength, 0.0f, 0.3f);
        if (systemRenderer_ && systemRenderer_->planets()) {
            // Chunks split when wider than this many pixels (64 grid cells each).
            float detail = 1000.0f / systemRenderer_->planets()->lodPixels;
            if (ImGui::SliderFloat("Terrain detail", &detail, 0.6f, 3.0f, "%.2f"))
                systemRenderer_->planets()->lodPixels = 1000.0f / detail;
        }
        ImGui::Checkbox("Orbits (O)", &systemRenderer_->showOrbits);
        ImGui::SameLine();
        ImGui::Checkbox("Labels (L)", &showLabels_);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Names in the sky. The system view (V) has both");
        // Dead stars, near and far.
        auto jump = [&](const StarDesc& s) {
            Selection sl;
            sl.kind = Selection::StarK;
            sl.id = s.id;
            sl.star = s;
            select(sl);
            startGoto();
        };
        StarDesc found;
        ImGui::TextUnformatted("Go to the nearest:");
        ImGui::SameLine();
        if (ImGui::Button("Black hole") && findCompact(StarKind::BlackHole, 0, found)) jump(found);
        ImGui::SameLine();
        if (ImGui::Button("Neutron star") && findCompact(StarKind::NeutronStar, 0, found)) jump(found);
        ImGui::SameLine();
        if (ImGui::Button("Galactic centre") && world_->host) jump(galacticCentre(*world_->host));
        ImGui::Checkbox("Mountain shadows", &systemRenderer_->planets()->terrainShadows);
        ImGui::SameLine();
        ImGui::Checkbox("Cloud shadows", &systemRenderer_->planets()->cloudShadows);
        ImGui::SameLine();
        ImGui::Checkbox("High clouds", &systemRenderer_->planets()->highClouds);
        ImGui::SameLine();
        ImGui::Checkbox("Fine clouds", &systemRenderer_->planets()->fineClouds);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clouds sharpen sooner when the view moves, at some cost in speed");
        float fov = (float)(cam_.fovY * 180.0 / PI);
        if (ImGui::SliderFloat("Field of view", &fov, 5, 120)) cam_.fovY = fov * PI / 180.0;
        ImGui::End();
    }
    drawMap();
    drawSystemMap();

    if (showHelp_) {
        ImGui::Begin("Controls", &showHelp_, ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::TextUnformatted(
            "Left drag             look around\n"
            "Right drag            orbit the selection\n"
            "Left click            select object (double click: go to)\n"
            "W A S D / R F         move forward/left/back/right, up/down\n"
            "Q / E                 roll\n"
            "Mouse wheel           flying speed (with Shift: ten times per step)\n"
            "G                     go to selection\n"
            "C                     center view on selection\n"
            "H                     return home\n"
            "Space                 pause time\n"
            ", / . / '/'           slower / faster / real time\n"
            "Backspace             reverse time\n"
            "Z / X                 zoom in / out\n"
            "O                     toggle orbits\n"
            "N                     Newtonian ship mode (gravity, thrust, landing)\n"
            "K                     enter a circular orbit around the nearest body\n"
            "V                     system view: orbits, moons, asteroids, comets, to scale\n"
            "M                     map of the selected (or nearest) world\n"
            "L                     names of what is in the sky\n"
            "Tab                   hide UI, F12 screenshot, F5 reload shaders");
        ImGui::End();
    }
}

// Everything in the system, the small ones by families.
void App::drawBodyList() {
    StarSystem& sys = *world_->system;
    auto row = [&](size_t i, float indent) {
        const Body& b = sys.bodies[i];
        if (indent > 0) ImGui::Indent(indent); // (nought would mean the usual step)
        bool selected = sel_.kind == Selection::BodyK && sel_.id == b.id;
        char buf[160];
        snprintf(buf, sizeof buf, "%s  (%s)##%zu", b.name.c_str(), b.type == BodyType::Star ? b.star.spectralClass().c_str() : kindName(b), i);
        if (ImGui::Selectable(buf, selected)) {
            Selection s;
            s.kind = Selection::BodyK;
            s.id = b.id;
            s.body = (int)i;
            select(s);
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
            startGoto();
            systemMap_.visible = false;
        }
        if (indent > 0) ImGui::Unindent(indent);
    };
    // Every planet with its moons.
    auto moonOf = [&](int i) { const Body& b = sys.bodies[i]; return b.level == 2 && b.parent >= 0 && sys.bodies[b.parent].alive ? b.parent : -1; };
    for (int i : sys.heavy()) {
        if (moonOf(i) >= 0) continue;
        row(i, sys.bodies[i].level * 12.0f);
        for (int k : sys.heavy())
            if (moonOf(k) == i) row(k, sys.bodies[k].level * 12.0f);
    }
    // The small ones folded away: comets first, then belts and the like, then moons by planet.
    const std::vector<Family>& all = sys.families();
    if (!all.empty()) ImGui::Separator();
    auto moons = [](const Family& f) { return f.name.rfind("Moon of ", 0) == 0; };
    for (int pass = 0; pass < 3; pass++)
        for (const Family& f : all) {
            if ((f.name == "Comets" ? 0 : moons(f) ? 2 : 1) != pass) continue;
            std::string head = moons(f) ? "Small moons of " + f.name.substr(8) : f.name;
            if (!ImGui::TreeNodeEx(f.name.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth, "%s (%zu)", head.c_str(), f.members.size())) continue;
            ImGuiListClipper clip;
            clip.Begin((int)f.members.size());
            while (clip.Step())
                for (int k = clip.DisplayStart; k < clip.DisplayEnd; k++) row(f.members[k], 4.0f);
            ImGui::TreePop();
        }
}

void App::drawSystemMap() {
    if (!systemMap_.visible || !world_->system) return;
    const StarSystem& sys = *world_->system;
    SystemMap::Context c{&sys, world_->simTime, cam_.pos - sys.origin, sel_.kind == Selection::BodyK ? sel_.id : 0, clicks_, formatTime(world_->simTime),
                         [&] {
                             if (ImGui::SmallButton("<<")) world_->timeWarp = std::max(world_->timeWarp / 10.0, 1e-6);
                             ImGui::SameLine();
                             if (ImGui::SmallButton(world_->paused ? "Play##t" : "Pause##t")) world_->paused = !world_->paused;
                             ImGui::SameLine();
                             if (ImGui::SmallButton(">>")) world_->timeWarp = std::min(world_->timeWarp * 10.0, 1e10);
                             ImGui::SameLine();
                             if (ImGui::SmallButton("1x")) world_->timeWarp = 1;
                             ImGui::SameLine();
                             ImGui::TextUnformatted(formatWarp(world_->timeWarp).c_str());
                         },
                         [&] { drawSystemSide(); }, [](double m) { return formatDistance(m); }};
    SystemMap::Result res = systemMap_.draw(c);
    if (res.picked && !res.select) select(Selection());
    if (res.select) {
        int i = sys.findById(res.select);
        if (i >= 0) {
            Selection s;
            s.kind = Selection::BodyK;
            s.id = res.select;
            s.body = i;
            select(s);
            if (res.visit) {
                startGoto();
                systemMap_.visible = false;
            }
        }
    }
}

// Beside the system view: what is selected, and the list to select from.
void App::drawSystemSide() {
    const StarSystem& sys = *world_->system;
    int i = sel_.kind == Selection::BodyK ? sys.findById(sel_.id) : -1;
    if (i >= 0) {
        const Body& b = sys.bodies[i];
        ImGui::TextColored(ImVec4(1, 0.86f, 0.4f, 1), "%s", b.name.c_str());
        ImGui::TextWrapped("%s", bodyTypeDescription(b));
        if (b.small) ImGui::Text("%.3g km across", 2.0 * b.radius / 1e3);
        else ImGui::Text("Radius %s", formatDistance(b.radius).c_str());
        double a, e;
        dvec3 peri, nrm;
        if (i > 0 && sys.osculating(i, a, e, peri, nrm)) {
            double M = (b.parent >= 0 ? sys.bodies[b.parent].mass : sys.bodies[0].mass) + b.mass, P = TAU * std::sqrt(a * a * a / (G * M));
            ImGui::Text("Between %s and %s", formatDistance(a * (1 - e)).c_str(), formatDistance(a * (1 + e)).c_str());
            if (P > 1000 * DAY) ImGui::Text("Once round in %.4g years", P / YEAR);
            else if (P > 2 * DAY) ImGui::Text("Once round in %.4g days", P / DAY);
            else ImGui::Text("Once round in %.3g hours", P / 3600);
        } else if (i > 0) ImGui::TextUnformatted("On its way out: not bound");
        if (ImGui::Button("Go there (G)")) {
            startGoto();
            systemMap_.visible = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Centre (C)")) systemMap_.focus(b.id);
        if (WorldMap::mappable(b)) {
            ImGui::SameLine();
            if (ImGui::Button("Map (M)##its")) {
                toggleMap();
                systemMap_.visible = false;
            }
        }
        ImGui::Separator();
    }
    ImGui::BeginChild("##list");
    drawBodyList();
    ImGui::EndChild();
}

// The map of the selected world, or of the nearest one that has a surface.
void App::toggleMap() {
    if (!world_->system) return;
    const StarSystem& sys = *world_->system;
    int pick = sel_.kind == Selection::BodyK ? sys.findById(sel_.id) : -1;
    if (pick < 0 || !WorldMap::mappable(sys.bodies[pick])) {
        double best = 1e300;
        pick = -1;
        for (size_t i = 0; i < sys.bodies.size(); i++) {
            if (!WorldMap::mappable(sys.bodies[i])) continue;
            double d = glm::length(sys.bodyPos((int)i) - cam_.pos) - sys.bodies[i].radius;
            if (d < best) best = d, pick = (int)i;
        }
    }
    if (pick < 0) return;
    bool same = mapBody_ == sys.bodies[pick].id;
    mapBody_ = sys.bodies[pick].id;
    map_.visible = !(map_.visible && same);
}

void App::drawMap() {
    if (!map_.visible || !world_->system) return;
    const StarSystem& sys = *world_->system;
    int i = sys.findById(mapBody_);
    if (i < 0 || !WorldMap::mappable(sys.bodies[i])) {
        map_.visible = false;
        return;
    }
    systemRenderer_->planets()->keepLive(renderer_, sys, i, world_->simTime);
    dquat toBody = glm::inverse(sys.bodies[i].orientation(world_->simTime));
    WorldMap::Context c{&sys, i, systemRenderer_->planets(), world_->simTime, toBody * dvec3(cam_.pos - sys.bodyPos(i)), toBody * (cam_.orient * dvec3(0, 0, -1)), formatTime(world_->simTime) + (world_->paused ? "  (paused)" : "  " + formatWarp(world_->timeWarp))};
    WorldMap::Travel go = map_.draw(c);
    if (mapLookIn_ > 0 && --mapLookIn_ == 0) map_.look(mapLook_.y, mapLook_.z, mapLook_.x);
    if (go.wanted) {
        std::ostringstream o;
        o.precision(10);
        o << "surface " << i << " 2500 " << go.lat << " " << go.lon << " -12";
        script_.push_front(o.str());
        map_.visible = false;
    }
}

// Takes in a frame for the flicker command. After the last one, logs a verdict:
//  jumps: how much of the picture changes at one frame far more than it usually does there;
//  tremble: how much of it goes back and forth all the time (each frame is held against the
//  middle between the ones before and after, so smooth change does not count);
//  rush: how much of it changes smoothly but too fast. A second later, a spot may show what
//  was near it before (clouds and their shadows drift), but hardly anything else;
//  mesh: how much of the last frame has a pattern that repeats every 2, 3 or 4 pixels.
void App::watchFlicker() {
    FlickerWatch& f = flicker_;
    PlanetRenderer* pr = systemRenderer_->planets();
    const size_t P = (size_t)width_ * height_;
    const int W = width_ / 4, H = height_ / 4;
    std::vector<uint8_t> px(P * 4), now(P);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    std::vector<float> lum((size_t)W * H);
    if (f.frames == 0) f.tremble.assign(P, 0.0f), f.mean.assign(P, 0.0f);
    JobSystem::get().parallelFor(H, [&](int by) {
        for (int y = by * 4; y < by * 4 + 4; y++)
            for (int x = 0; x < W * 4; x++) {
                size_t i = (size_t)y * width_ + x;
                const uint8_t* p = &px[i * 4];
                now[i] = (uint8_t)((p[0] * 77 + p[1] * 153 + p[2] * 26) >> 8);
                lum[(size_t)by * W + x / 4] += (p[0] * 0.3f + p[1] * 0.6f + p[2] * 0.1f) / 16.0f;
                f.mean[i] += now[i];
                if (f.frames >= 2) f.tremble[i] += std::max(std::abs(f.last[i] - 0.5f * (now[i] + f.last2[i])) - 0.5f, 0.0f);
            }
    });
    f.last2.swap(f.last);
    f.last.swap(now);
    f.blocks.push_back(std::move(lum));
    f.events.push_back(pr->events);
    f.time.push_back(wallTime_);
    pr->events = 0;
    f.frames++;
    if (--f.left > 0) return;

    static const char* names[] = {"shadow0", "shadow1", "shadow2", "shadow3", "cloudshadow0", "cloudshadow1", "weather", "fogmap", "weathermaps", "cloudsafresh", "chunks"};
    auto what = [&](uint32_t e) {
        std::string s;
        for (int k = 0; k < 11; k++)
            if (e >> k & 1) s += std::string(s.empty() ? "" : " ") + names[k];
        return s.empty() ? std::string("nothing known") : s;
    };
    const int T = f.frames - 1;
    std::vector<int> jumps(T, 0);
    std::vector<double> cx(T, 0.0), cy(T, 0.0);
    std::vector<uint8_t> map((size_t)W * H * 3);
    std::vector<float> d(T), sorted(T);
    for (int i = 0; i < W * H; i++) {
        for (int t = 0; t < T; t++) d[t] = std::abs(f.blocks[t + 1][i] - f.blocks[t][i]);
        sorted = d;
        std::nth_element(sorted.begin(), sorted.begin() + T * 3 / 4, sorted.end());
        float usual = sorted[T * 3 / 4], limit = std::max(1.5f + 0.02f * f.blocks[0][i], usual * 5.0f), most = 0.0f;
        for (int t = 0; t < T; t++) {
            most = std::max(most, d[t] - usual);
            if (d[t] <= limit) continue;
            jumps[t]++;
            cx[t] += i % W;
            cy[t] += H - 1 - i / W;
        }
        map[((size_t)(H - 1 - i / W) * W + i % W) * 3] = (uint8_t)std::clamp(most * 16.0f, 0.0f, 255.0f);
    }
    // Pixels that tremble by more than one level and one part in forty, and where most of them are.
    size_t shaky = 0;
    const int GX = 16, GY = 9;
    std::vector<int> grid(GX * GY, 0);
    double all = 0.0;
    for (int y = 0; y < H * 4; y++)
        for (int x = 0; x < W * 4; x++) {
            size_t i = (size_t)y * width_ + x;
            float m = f.mean[i] / f.frames, tr = f.tremble[i] / std::max(f.frames - 2, 1);
            all += tr;
            uint8_t& g = map[((size_t)(H - 1 - y / 4) * W + x / 4) * 3 + 1];
            g = std::max(g, (uint8_t)std::clamp(tr * 40.0f, 0.0f, 255.0f));
            if (tr < 1.0f || tr < m * 0.025f) continue;
            shaky++;
            grid[(size_t)((height_ - 1 - y) * GY / height_) * GX + x * GX / width_]++;
        }
    int worst = (int)(std::max_element(grid.begin(), grid.end()) - grid.begin());
    double rush = 0.0, rushX = 0.0, rushY = 0.0, rushAt = 0.0, rushBy = 0.0;
    {
        const int NEAR = 4; // blocks: 16 pixels of drift a second
        std::vector<float> lo((size_t)W * H), hi((size_t)W * H), lo2((size_t)W * H), hi2((size_t)W * H);
        // (Means of three frames: jumps and trembling are counted above.)
        auto at = [&](int t, int i) { return (f.blocks[t - 1][i] + f.blocks[t][i] + f.blocks[t + 1][i]) / 3.0f; };
        for (int a = 1, b = 1; a + 1 < f.frames; a += 8) {
            while (b + 1 < f.frames && f.time[b] - f.time[a] < 1.0) b++;
            if (b + 1 >= f.frames) break;
            for (int pass = 0; pass < 2; pass++)
                JobSystem::get().parallelFor(H, [&](int y) {
                    for (int x = 0; x < W; x++) {
                        float l = 1e9f, h = -1e9f;
                        for (int k = -NEAR; k <= NEAR; k++) {
                            int j = pass == 0 ? y * W + std::clamp(x + k, 0, W - 1) : std::clamp(y + k, 0, H - 1) * W + x;
                            l = std::min(l, pass == 0 ? at(a, j) : lo2[j]);
                            h = std::max(h, pass == 0 ? at(a, j) : hi2[j]);
                        }
                        (pass == 0 ? lo2 : lo)[(size_t)y * W + x] = l;
                        (pass == 0 ? hi2 : hi)[(size_t)y * W + x] = h;
                    }
                });
            int n = 0;
            double sx = 0, sy = 0, by = 0;
            for (int i = 0; i < W * H; i++) {
                float v = at(b, i), off = std::max(v - hi[i], lo[i] - v) / (float)(f.time[b] - f.time[a]);
                uint8_t& m = map[((size_t)(H - 1 - i / W) * W + i % W) * 3 + 2];
                m = std::max(m, (uint8_t)std::clamp(off * 30.0f, 0.0f, 255.0f));
                if (off < 1.5f + 0.02f * hi[i]) continue;
                n++;
                sx += i % W;
                sy += H - 1 - i / W;
                by += off;
            }
            double share = 100.0 * n / (W * H);
            if (share > rush) rush = share, rushX = sx / n * 4, rushY = sy / n * 4, rushAt = f.time[a] - f.time[0], rushBy = by / n;
        }
    }
    std::vector<int> bad;
    for (int t = 0; t < T; t++)
        if (jumps[t] > W * H / 1000) bad.push_back(t);
    double shake = 100.0 * shaky / P;
    double mesh = 0.0, meshX = 0.0, meshY = 0.0;
    {
        const int B = 36; // a multiple of all the periods
        int n = 0, tiles = 0;
        auto at = [&](int x, int y) { return (float)f.last[(size_t)y * width_ + x]; };
        for (int ty = 0; (ty + 1) * B + 2 < height_; ty++)
            for (int tx = 0; (tx + 1) * B + 2 < width_; tx++) {
                tiles++;
                std::vector<float> hp((size_t)B * B);
                double level = 0.0;
                for (int y = 0; y < B; y++)
                    for (int x = 0; x < B; x++) {
                        int X = tx * B + x + 1, Y = ty * B + y + 1;
                        // Against the middle between the neighbours, whatever way the picture slopes.
                        float v = at(X, Y) - 0.25f * (at(X - 1, Y) + at(X + 1, Y) + at(X, Y - 1) + at(X, Y + 1));
                        hp[(size_t)y * B + x] = std::clamp(v, -12.0f, 12.0f);
                        level += at(X, Y);
                    }
                // Nine parts of the tile must agree on a pattern, compared between those that share
                // neither rows nor columns (streaks repeat along those by chance).
                bool found = false;
                for (int p = 2; p <= 4 && !found; p++) {
                    std::array<std::array<double, 16>, 9> part{};
                    for (int y = 0; y < B; y++)
                        for (int x = 0; x < B; x++) part[y / 12 * 3 + x / 12][(y % p) * p + x % p] += hp[(size_t)y * B + x] * p * p / 144.0;
                    for (auto& q : part) {
                        double mid = 0.0;
                        for (int c = 0; c < p * p; c++) mid += q[c] / (p * p);
                        for (int c = 0; c < p * p; c++) q[c] -= mid;
                    }
                    double sum = 0.0, sum2 = 0.0;
                    int pairs = 0;
                    for (int i = 0; i < 9; i++)
                        for (int j = i + 1; j < 9; j++) {
                            if (i / 3 == j / 3 || i % 3 == j % 3) continue;
                            double dot = 0.0;
                            for (int c = 0; c < p * p; c++) dot += part[i][c] * part[j][c] / (p * p);
                            sum += dot;
                            sum2 += dot * dot;
                            pairs++;
                        }
                    double mean = sum / pairs, err = std::sqrt(std::max(sum2 / pairs - mean * mean, 0.0) / pairs) + 1e-9;
                    double seen = std::max(0.5, 0.0045 * level / (B * B)); // (fainter ones do not show)
                    found = mean > 4.0 * err && mean > seen * seen;
                }
                if (!found) continue;
                n++;
                for (int y = ty * B / 4; y < (ty + 1) * B / 4; y++) // (grey in the map)
                    for (int x = tx * B / 4; x < (tx + 1) * B / 4; x++)
                        for (int c = 0; c < 3; c++) map[((size_t)(H - 1 - y) * W + x) * 3 + c] = std::max<uint8_t>(map[((size_t)(H - 1 - y) * W + x) * 3 + c], 110);
                meshX += (tx + 0.5) * B;
                meshY += height_ - (ty + 0.5) * B;
            }
        mesh = 100.0 * n / std::max(tiles, 1);
        if (n) meshX /= n, meshY /= n;
    }
    bool ok = bad.empty() && shake < 0.1 && rush < 0.2 && mesh < 2.5; // (detail of a pixel or two makes for some of it)
    LOGI("flicker %s: %s (%d frames, %.1f s; %zu with jumps, %.3f%% trembles, %.3f%% rushes, %.1f%% mesh; %.3f levels on average)", f.label.c_str(), f.touched ? "INVALID, controls used" : ok ? "OK" : "FAIL", f.frames,
         f.time.back() - f.time.front(), bad.size(), shake, rush, mesh, all / P);
    if (shake >= 0.1) LOGI("  trembles most about x %d y %d (%.0f%% of it)", (worst % GX * 2 + 1) * width_ / GX / 2, (worst / GX * 2 + 1) * height_ / GY / 2, 100.0 * grid[worst] / shaky);
    if (mesh >= 2.5) LOGI("  a mesh about x %.0f y %.0f", meshX, meshY);
    if (rush >= 0.2) LOGI("  rushes most about x %.0f y %.0f, %.1f s in: by %.1f levels a second", rushX, rushY, rushAt, rushBy);
    if (bad.size() > 2) {
        std::vector<double> gaps;
        for (size_t k = 1; k < bad.size(); k++) gaps.push_back(f.time[bad[k] + 1] - f.time[bad[k - 1] + 1]);
        std::sort(gaps.begin(), gaps.end());
        LOGI("  a jump about every %.2f s", gaps[gaps.size() / 2]);
    }
    std::stable_sort(bad.begin(), bad.end(), [&](int a, int b) { return jumps[a] > jumps[b]; });
    for (size_t k = 0; k < std::min<size_t>(bad.size(), 6); k++) {
        int t = bad[k];
        LOGI("  frame %d: %.2f%% of the picture jumps, about x %.0f y %.0f; renewed: %s", t + 1, 100.0 * jumps[t] / (W * H), cx[t] / jumps[t] * 4, cy[t] / jumps[t] * 4,
             what(f.events[t + 1]).c_str());
    }
    // (Red: what jumped, green: what trembles, blue: what rushes, grey: a mesh.)
    if (!f.path.empty() && stbi_write_png(f.path.c_str(), W, H, 3, map.data(), W * 3)) LOGI("saved %s", f.path.c_str());
    f = FlickerWatch();
}

void App::saveScreenshot(const std::string& path) {
    std::vector<uint8_t> px((size_t)width_ * height_ * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    std::vector<uint8_t> flipped(px.size());
    for (int y = 0; y < height_; y++)
        memcpy(&flipped[(size_t)y * width_ * 4], &px[(size_t)(height_ - 1 - y) * width_ * 4], (size_t)width_ * 4);
    for (size_t i = 3; i < flipped.size(); i += 4) flipped[i] = 255;
    if (path.size() > 4 && path.compare(path.size() - 4, 4, ".ppm") == 0) {
        // Uncompressed, for frame-by-frame comparisons in tests.
        FILE* f = fopen(path.c_str(), "wb");
        if (!f) {
            LOGE("failed to save %s", path.c_str());
            return;
        }
        fprintf(f, "P6\n%d %d\n255\n", width_, height_);
        for (size_t i = 0; i < flipped.size(); i += 4) fwrite(&flipped[i], 1, 3, f);
        fclose(f);
        LOGI("saved %s", path.c_str());
        return;
    }
    if (stbi_write_png(path.c_str(), width_, height_, 4, flipped.data(), width_ * 4)) LOGI("saved %s", path.c_str());
    else LOGE("failed to save %s", path.c_str());
}

void App::runScript() {
    if (scriptWait_ > 0) {
        scriptWait_--;
        return;
    }
    while (!script_.empty() && scriptWait_ == 0) {
        std::string line = script_.front();
        script_.pop_front();
        std::istringstream ss(line);
        std::string cmd;
        ss >> cmd;
        if (cmd.empty() || cmd[0] == '#') continue;
        if (cmd != "listen") LOGI("script: %s", line.c_str());
        if (cmd == "wait") ss >> scriptWait_;
        else if (cmd == "seed") {
            std::string s;
            ss >> s;
            setSeed(s);
        } else if (cmd == "home") gotoHome();
        else if (cmd == "shot") {
            ss >> pendingShot_;
            break;
        } else if (cmd == "flicker") {
            // flicker <frames> <label> [picture]: watch that many frames; logs OK or FAIL with what
            // jumps, trembles or changes too fast, where and when (picture: a map: red, green, blue)
            {
                bool touched = flicker_.touched; // (since the last one: the view may be another)
                flicker_ = FlickerWatch();
                flicker_.touched = touched;
            }
            ss >> flicker_.left >> flicker_.label >> flicker_.path;
            flicker_.left = std::max(flicker_.left, 8);
            systemRenderer_->planets()->events = 0;
            scriptWait_ = flicker_.left + 1;
            break;
        } else if (cmd == "quit") running_ = false;
        else if (cmd == "ui") {
            int u;
            ss >> u;
            showUi_ = u != 0;
        } else if (cmd == "ready") {
            // ready <body> [tries]: wait until the maps of the planet and its weather are made (go near it first)
            int i = -1, tries = 80;
            ss >> i >> tries;
            if (!world_->system || i < 0 || i >= (int)world_->system->bodies.size() || !isRocky(world_->system->bodies[i].type)) {
                LOGW("ready: body %d has no maps to wait for", i);
                continue;
            }
            bool ok = world_->system && i >= 0 && i < (int)world_->system->bodies.size() && systemRenderer_->planets()->ready(world_->system->bodies[i]);
            if (!ok && tries > 0) {
                script_.push_front("ready " + std::to_string(i) + " " + std::to_string(tries - 1));
                scriptWait_ = 15;
            } else if (!ok) LOGW("ready: gave up on body %d", i);
        } else if (cmd == "warp") ss >> world_->timeWarp;
        else if (cmd == "pause") world_->paused = true;
        else if (cmd == "advance") {
            double t = 0.0;
            ss >> t;
            std::ostringstream o;
            o << std::setprecision(17) << "time " << world_->simTime + t;
            script_.push_front(o.str());
        } else if (cmd == "time") {
            // time <seconds since the start> [tries]: go to that moment (the bodies are moved in small steps, only so
            // many at a time: some forty days a frame, then on from there)
            double to = world_->simTime;
            int tries = 500;
            ss >> to >> tries;
            if (std::abs(to - world_->simTime) > 1.0 && tries > 0) {
                world_->simTime = to;
                std::ostringstream o;
                o << std::setprecision(17) << "time " << to << ' ' << tries - 1;
                script_.push_front(o.str());
                scriptWait_ = 1;
                break;
            }
            world_->simTime = to;
        } else if (cmd == "speed") {
            // speed <m/s>: like turning the wheel
            ss >> speed_;
            speed_ = std::clamp(speed_, 0.1, 1e7 * LY);
        } else if (cmd == "fov") {
            double f;
            ss >> f;
            cam_.fovY = f * PI / 180.0;
        } else if (cmd == "galaxyview") {
            // galaxyview <distance in radii> <elevation deg>
            double dist, elev;
            ss >> dist >> elev;
            const Galaxy& g = world_->universe.home();
            dvec3 local(std::cos(elev * PI / 180.0), 0, std::sin(elev * PI / 180.0));
            cam_.pos = g.fromLocalLy(local * dist * g.radius);
            camFrameId_ = 0;
            lookAt(g.pos - cam_.pos);
        } else if (cmd == "galpos") {
            // galpos x y z (galaxy-local light years in the home galaxy) then look at the centre
            dvec3 p;
            ss >> p.x >> p.y >> p.z;
            const Galaxy& g = world_->universe.home();
            cam_.pos = g.fromLocalLy(p);
            camFrameId_ = 0;
            lookAt(g.pos - cam_.pos);
        } else if (cmd == "look") {
            // look yaw pitch (degrees, relative)
            double yaw, pitch;
            ss >> yaw >> pitch;
            // Same path as mouse dragging.
            pendingYaw_ += yaw * PI / 180.0;
            pendingPitch_ += pitch * PI / 180.0;
        } else if (cmd == "body") {
            // body <index> <distance in radii> <lat> <lon>: camera above a body looking at its centre
            int i;
            double dist, lat, lon;
            ss >> i >> dist >> lat >> lon;
            if (world_->system && i >= 0 && i < (int)world_->system->bodies.size()) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dquat q = b.orientation(world_->simTime);
                double la = lat * PI / 180.0, lo = lon * PI / 180.0;
                dvec3 dirB(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
                dvec3 dirW = q * dirB;
                cam_.pos = sys.bodyPos(i) + dirW * (b.radius * dist);
                lookAt(-dirW);
                attachToBody(i);
                Selection s;
                s.kind = Selection::BodyK;
                s.id = b.id;
                s.body = i;
                select(s);
            }
        } else if (cmd == "bodyframe") {
            // bodyframe <index> <x y z> <qw qx qy qz>: exact camera position and rotation in the
            // body's rotating frame (as stored in camLocalPos_/camLocalRot_), for reproducing a view
            int i;
            dvec3 p;
            dquat rq;
            ss >> i >> p.x >> p.y >> p.z >> rq.w >> rq.x >> rq.y >> rq.z;
            if (world_->system && i >= 0 && i < (int)world_->system->bodies.size()) {
                StarSystem& sys = *world_->system;
                dquat q = sys.bodies[i].orientation(world_->simTime);
                cam_.pos = sys.bodyPos(i) + q * p;
                cam_.orient = glm::normalize(q * rq);
                cam_.vel = dvec3(0);
                attachToBody(i);
            }
        } else if (cmd == "clouddrift") {
            // clouddrift <body> [33 numbers]: how far the patterns of its clouds have drifted: log it, or set it, to have
            // the very same clouds again (with `bodyframe` and `advance`)
            int i = -1;
            ss >> i;
            if (!world_->system || i < 0 || i >= (int)world_->system->bodies.size()) continue;
            const std::vector<dvec3*> all = systemRenderer_->planets()->cloudDrift(world_->system->bodies[i]);
            std::string now;
            for (dvec3* v : all) {
                dvec3 to;
                if (ss >> to.x >> to.y >> to.z) *v = to;
                char buf[96];
                snprintf(buf, sizeof buf, " %.3f %.3f %.3f", v->x, v->y, v->z);
                now += buf;
            }
            LOGI("clouddrift %d%s", i, now.c_str());
        } else if (cmd == "surface") {
            // surface <index> <altitude m> <lat> <lon> <pitch deg>: stand above terrain looking at the horizon
            int i;
            double alt, lat, lon, pitch;
            ss >> i >> alt >> lat >> lon >> pitch;
            if (world_->system && i >= 0 && i < (int)world_->system->bodies.size()) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dquat q = b.orientation(world_->simTime);
                double la = lat * PI / 180.0, lo = lon * PI / 180.0;
                dvec3 dirB(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
                double h = systemRenderer_->surfaceHeight(*world_, i, dirB);
                dvec3 dirW = q * dirB;
                cam_.pos = sys.bodyPos(i) + dirW * (b.radius + std::max(h, 0.0) + alt);
                dvec3 north = q * dvec3(0, 0, 1);
                dvec3 east = glm::normalize(glm::cross(north, dirW));
                dvec3 northT = glm::cross(dirW, east);
                double p = pitch * PI / 180.0;
                lookAt(northT * std::cos(p) + dirW * std::sin(p), &dirW);
                attachToBody(i);
            }
        } else if (cmd == "cloudview") {
            // cloudview <body> <cloud|overcast|rain|snow|storm|stratus|stratocumulus|towering|anvil|altostratus|altocumulus|
            // cirrus|veil|ripples|dust> <distance m> <altitude m> <pitch>: find the
            // strongest such weather on the day side and look at it from <distance> to its south
            int i;
            std::string kind;
            double dist, alt, pitch;
            ss >> i >> kind >> dist >> alt >> pitch;
            if (world_->system && i >= 0 && i < (int)world_->system->bodies.size()) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dvec3 sunDir;
                sys.irradiance(b.pos, &sunDir);
                dvec3 sb = glm::normalize(glm::inverse(b.orientation(world_->simTime)) * sunDir);
                double slat = std::asin(sb.z) * 180.0 / PI, slon = std::atan2(sb.y, sb.x) * 180.0 / PI;
                if (kind.rfind("night", 0) == 0) { // e.g. "nightstorm": search the night side
                    kind = kind.substr(5);
                    slat = -slat;
                    slon += 180.0;
                }
                std::vector<vec3> dirs;
                std::vector<dvec2> ll;
                for (int y = 0; y < 64; y++)
                    for (int x = 0; x < 64; x++) {
                        double la = std::clamp(slat - 50.0 + 100.0 * y / 63.0, -75.0, 75.0), lo = slon - 60.0 + 120.0 * x / 63.0;
                        double lr = la * PI / 180.0, orr = lo * PI / 180.0;
                        dirs.push_back(vec3(std::cos(lr) * std::cos(orr), std::cos(lr) * std::sin(orr), std::sin(lr)));
                        ll.push_back(dvec2(la, lo));
                    }
                std::vector<vec4> w, hi;
                const PlanetMacro* mac = systemRenderer_->planets()->macro(b.id);
                if (systemRenderer_->planets()->probeWeather(b, dirs, w, &hi)) {
                    double best = -1e9;
                    size_t bi = 0;
                    for (size_t k = 0; k < w.size(); k++) {
                        if (kind == "snow") { // precipitation over freezing ground
                            vec4 m0, m1;
                            if (!mac) break;
                            mac->sample(dvec3(dirs[k]), m0, m1);
                            double s = (m1.x < -1.0f && m0.x > 0.0f) ? w[k].z : -1.0;
                            if (s > best) { best = s; bi = k; }
                            continue;
                        }
                        // cloud: a broken cumulus field; overcast: the thickest cover.
                        double s = (kind == "rain" || kind == "shafts") ? w[k].z
                                   : kind == "storm"    ? w[k].w + w[k].y * 0.1
                                   : kind == "overcast" ? w[k].x * (0.6 + 0.4 * w[k].y)
                                                        : -std::abs(w[k].x - 0.6) - std::abs(w[k].y - 0.5) * 0.5;
                        // Particular kinds, with as little as possible of the rest in the way.
                        double low = w[k].x, hr = hi[k].x, hk = hi[k].y, mr = hi[k].z, mk = hi[k].w;
                        if (kind == "cirrus") s = hr - std::max(hk - 0.2, 0.0) * 2.0 - low * 1.5 - mr;
                        else if (kind == "veil") s = hr - std::abs(hk - 0.56) * 4.0 - low * 1.5 - mr;
                        else if (kind == "ripples") s = hr + std::min(hk - 0.9, 0.0) * 3.0 - low * 1.5 - mr;
                        else if (kind == "altocumulus") s = mr + mk - low * 1.5 - hr * 0.3;
                        else if (kind == "altostratus") s = mr - mk * 2.0 - low * 1.5;
                        else if (kind == "stratus") s = low - std::abs(w[k].y - 0.04) * 6.0;
                        else if (kind == "stratocumulus") s = -std::abs(low - 0.75) - std::abs(w[k].y - 0.22) * 6.0;
                        else if (kind == "towering") s = -std::abs(low - 0.6) - std::abs(w[k].y - 0.74) * 5.0;
                        else if (kind == "anvil") s = w[k].y * 2.0 + w[k].w - std::abs(low - 0.8);
                        else if (kind == "dust") s = w[k].z;
                        s -= std::abs(ll[k].x - slat) * 0.002;
                        if (s > best) { best = s; bi = k; }
                    }
                    LOGI("cloudview %s at lat %.2f lon %.2f: cover %.2f type %.2f rain %.2f storm %.2f", kind.c_str(), ll[bi].x, ll[bi].y,
                         w[bi].x, w[bi].y, w[bi].z, w[bi].w);
                    if (kind == "shafts" || kind == "anvil") {
                        // Watch the storm from the nearest clear air 30-250 km away.
                        dvec3 target(dirs[bi]);
                        // A fine grid of probes within 250 km of the storm.
                        dvec3 e1 = glm::normalize(glm::cross(dvec3(0, 0, 1), target)), e2 = glm::cross(target, e1);
                        std::vector<vec3> near;
                        for (int y = -24; y <= 24; y++)
                            for (int x = -24; x <= 24; x++)
                                near.push_back(vec3(glm::normalize(target + (e1 * (double)x + e2 * (double)y) * (250000.0 / 24.0 / b.radius))));
                        std::vector<vec4> nw, nh;
                        systemRenderer_->planets()->probeWeather(b, near, nw, &nh);
                        double bestS = 1e30, bestD = 0;
                        dvec3 posB = target;
                        for (size_t k = 0; k < nw.size(); k++) {
                            double dd = std::acos(std::clamp(glm::dot(dvec3(near[k]), target), -1.0, 1.0)) * b.radius;
                            double sc = nw[k].x + nw[k].z * 3.0 + (kind == "anvil" ? nh[k].x + nh[k].z : 0.0f) + dd / 1e6; // least cloud and rain, then nearest
                            if (dd > 30000.0 && sc < bestS) { bestS = sc; bestD = dd; posB = dvec3(near[k]); }
                        }
                        double ground = systemRenderer_->surfaceHeight(*world_, i, posB);
                        dquat q = b.orientation(world_->simTime);
                        dvec3 posW = q * posB;
                        cam_.pos = sys.bodyPos(i) + posW * (b.radius + ground + alt);
                        dvec3 toT = q * target - posW * glm::dot(q * target, posW);
                        double p = pitch * PI / 180.0;
                        lookAt(glm::normalize(toT) * std::cos(p) + posW * std::sin(p), &posW);
                        attachToBody(i);
                        LOGI("cloudview shafts: watching from %.0f km", bestD / 1000.0);
                        continue;
                    }
                    std::ostringstream o;
                    o << "surface " << i << " " << alt << " " << (ll[bi].x - dist / b.radius * 180.0 / PI) << " " << ll[bi].y << " " << pitch;
                    script_.push_front(o.str());
                } else LOGW("cloudview: no weather map yet");
            }
        } else if (cmd == "feature") {
            // feature <body> <volcano|cliff|terrace|flat|hilly> <distance m> <altitude m> <pitch>:
            // find the strongest such site on the day side (sampling the CPU relief) and look
            // at it from <distance> to its south
            int i;
            std::string kind;
            double dist, alt, pitch;
            ss >> i >> kind >> dist >> alt >> pitch;
            const PlanetMacro* m = world_->system ? systemRenderer_->planets()->macro(world_->system->bodies[i].id) : nullptr;
            if (m) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dvec3 sunDir;
                sys.irradiance(b.pos, &sunDir);
                dvec3 sb = glm::normalize(glm::inverse(b.orientation(world_->simTime)) * sunDir);
                double slat = std::asin(sb.z) * 180.0 / PI, slon = std::atan2(sb.y, sb.x) * 180.0 / PI;
                double best = -1e9, bl = slat, bo = slon;
                Rng r(frame_ + 17);
                int kEnd = planetMaxOctave(m->shape.radius) + 1;
                int samples = kind == "volcano" ? 40000 : 6000; // cones are small targets
                for (int k = 0; k < samples; k++) {
                    double la = std::clamp(slat + r.range(-50, 50), -70.0, 70.0), lo = slon + r.range(-60, 60);
                    double lr = la * PI / 180.0, orr = lo * PI / 180.0;
                    dvec3 d(std::cos(lr) * std::cos(orr), std::cos(lr) * std::sin(orr), std::sin(lr));
                    vec4 a0, a1;
                    m->sample(d, a0, a1);
                    if (m->hasSea && a0.x < 20.0f) continue;
                    sh::OctaveSet o;
                    sh::computeOctaves(d, o);
                    vec4 rel = sh::surfaceRelief(o, m->shape, a0.x, a1.z, a1.y, 0.0f, kEnd, 40.0f);
                    double score = kind == "volcano" ? rel.z : kind == "cliff" ? rel.y : kind == "terrace" ? (1.0 - a1.y) * m->shape.terraces
                                 : kind == "flat" ? -std::abs(rel.x) - a1.z * 100.0 : rel.x;
                    score -= std::abs(la - slat) * 0.002; // prefer well lit
                    if (score > best) { best = score; bl = la; bo = lo; }
                }
                LOGI("feature %s at lat %.3f lon %.3f (score %.3f)", kind.c_str(), bl, bo, best);
                // Height profile south to north through the site, as seen by the camera.
                std::string prof;
                for (int k = -20; k <= 20; k++) {
                    double la = (bl + dist / b.radius * 180.0 / PI * k / 20.0) * PI / 180.0, lo = bo * PI / 180.0;
                    dvec3 d(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
                    char buf[48];
                    vec4 a0, a1;
                    m->sample(d, a0, a1);
                    snprintf(buf, sizeof buf, "%.0f/%.0f ", m->height(d), a0.x);
                    prof += buf;
                }
                LOGI("feature profile (+-%.0f m): %s", dist, prof.c_str());
                std::ostringstream o;
                o << "surface " << i << " " << alt << " " << (bl - dist / b.radius * 180.0 / PI) << " " << bo << " " << pitch;
                script_.push_front(o.str());
            }
        } else if (cmd == "landview" || cmd == "peakview") {
            // landview|peakview <body> <altitude m> <pitch>: find land (or the highest ground) on the day side
            int i;
            double alt, pitch;
            ss >> i >> alt >> pitch;
            const PlanetMacro* m = world_->system ? systemRenderer_->planets()->macro(world_->system->bodies[i].id) : nullptr;
            if (m) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dvec3 sunDir;
                sys.irradiance(b.pos, &sunDir);
                dvec3 sb = glm::normalize(glm::inverse(b.orientation(world_->simTime)) * sunDir);
                double slat = std::asin(sb.z) * 180.0 / PI, slon = std::atan2(sb.y, sb.x) * 180.0 / PI;
                double bestScore = -1e9, bl = slat, bo = slon;
                Rng r(frame_);
                for (int k = 0; k < 3000; k++) {
                    double la = std::clamp(slat + r.range(-45, 45), -80.0, 80.0), lo = slon + r.range(-60, 60);
                    double lr = la * PI / 180.0, orr = lo * PI / 180.0;
                    dvec3 d(std::cos(lr) * std::cos(orr), std::cos(lr) * std::sin(orr), std::sin(lr));
                    vec4 a0, a1;
                    m->sample(d, a0, a1);
                    double score = cmd == "peakview" ? a0.x : (a0.x > 50 && a0.x < 800 ? 1000 - std::abs(la - slat) - std::abs(lo - slon) : -1e9);
                    if (score > bestScore) { bestScore = score; bl = la; bo = lo; }
                }
                std::ostringstream o;
                o << "surface " << i << " " << alt << " " << bl << " " << bo << " " << pitch;
                script_.push_front(o.str());
            }
        } else if (cmd == "lowsun") {
            // lowsun <body> <sun elevation deg> <altitude m> <pitch> <heading from the sun deg>: the most
            // rugged land where the sun stands that high
            int i;
            double elev, alt, pitch, head;
            ss >> i >> elev >> alt >> pitch >> head;
            const PlanetMacro* m = world_->system ? systemRenderer_->planets()->macro(world_->system->bodies[i].id) : nullptr;
            if (m) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dvec3 sunDir;
                sys.irradiance(b.pos, &sunDir);
                dquat q = b.orientation(world_->simTime);
                dvec3 sb = glm::normalize(glm::inverse(q) * sunDir);
                dvec3 e1 = glm::normalize(glm::cross(std::abs(sb.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0), sb)), e2 = glm::cross(sb, e1);
                double best = -1e9;
                dvec3 bd = sb;
                for (int k = 0; k < 720; k++) {
                    double a = k * PI / 360.0, z = (90.0 - elev) * PI / 180.0;
                    dvec3 d = sb * std::cos(z) + (e1 * std::cos(a) + e2 * std::sin(a)) * std::sin(z);
                    if (std::abs(d.z) > 0.85) continue;
                    vec4 a0, a1;
                    m->sample(d, a0, a1);
                    if (m->hasSea && a0.x < 50.0f) continue;
                    double score = a1.z + a0.x * 1e-5;
                    if (score > best) { best = score; bd = d; }
                }
                dvec3 up = q * bd;
                double h = systemRenderer_->surfaceHeight(*world_, i, bd);
                cam_.pos = sys.bodyPos(i) + up * (b.radius + h + alt);
                dvec3 toSun = glm::normalize(sunDir - up * glm::dot(sunDir, up));
                dvec3 side = glm::cross(toSun, up);
                double hr = head * PI / 180.0, p = pitch * PI / 180.0;
                lookAt((toSun * std::cos(hr) + side * std::sin(hr)) * std::cos(p) + up * std::sin(p), &up);
                attachToBody(i);
                LOGI("lowsun: lat %.3f lon %.3f, roughness %.2f, ground %.0f m", std::asin(bd.z) * 180.0 / PI, std::atan2(bd.y, bd.x) * 180.0 / PI, best, h);
            }
        } else if (cmd == "nightview") {
            // nightview <body> <distance in radii>: look at the dark side of a body
            int i;
            double dist;
            ss >> i >> dist;
            if (world_->system && i >= 0 && i < (int)world_->system->bodies.size()) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dvec3 sunDir;
                sys.irradiance(b.pos, &sunDir);
                dvec3 side = glm::normalize(glm::cross(sunDir, b.spinAxis));
                dvec3 dirW = glm::normalize(-sunDir * 0.6 + side * 0.6 + b.spinAxis * 0.45);
                cam_.pos = sys.bodyPos(i) + dirW * (b.radius * dist);
                lookAt(-dirW);
                attachToBody(i);
            }
        } else if (cmd == "dayview") {
            // dayview <body> <distance in radii>: look at the lit side of a body
            int i;
            double dist;
            ss >> i >> dist;
            if (world_->system && i >= 0 && i < (int)world_->system->bodies.size()) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dvec3 sunDir;
                sys.irradiance(b.pos, &sunDir);
                dvec3 side = glm::normalize(glm::cross(sunDir, b.spinAxis));
                dvec3 dirW = glm::normalize(sunDir * 0.5 + side * 0.8 + b.spinAxis * 0.25);
                cam_.pos = sys.bodyPos(i) + dirW * (b.radius * dist);
                lookAt(-dirW);
                attachToBody(i);
                Selection sl;
                sl.kind = Selection::BodyK;
                sl.id = b.id;
                sl.body = i;
                select(sl);
            }
        } else if (cmd == "daysurface") {
            // daysurface <body> <altitude m> <dlat> <dlon> <pitch>: like surface, relative to the subsolar point
            int i;
            double alt, dlat, dlon, pitch;
            ss >> i >> alt >> dlat >> dlon >> pitch;
            if (world_->system && i >= 0 && i < (int)world_->system->bodies.size()) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dvec3 sunDir;
                sys.irradiance(b.pos, &sunDir);
                dvec3 sb = glm::inverse(b.orientation(world_->simTime)) * sunDir;
                double lat = std::asin(std::clamp(sb.z, -1.0, 1.0)) * 180.0 / PI + dlat;
                double lon = std::atan2(sb.y, sb.x) * 180.0 / PI + dlon;
                std::ostringstream o;
                o << "surface " << i << " " << alt << " " << std::clamp(lat, -89.0, 89.0) << " " << lon << " " << pitch;
                script_.push_front(o.str());
            }
        } else if (cmd == "riverend") {
            // riverend <body> <kind> <rank> <altitude m> <pitch> [back m]: hover near where a river ends
            // (kinds: estuary delta birdsfoot cuspate tidal lakedelta saltlake saltpan inland dry sinkhole),
            // biggest first, in daylight; back: how far upstream of the end (default half the delta).
            int i, rank;
            std::string kind;
            double alt, pitch, back = -1.0;
            ss >> i >> kind >> rank >> alt >> pitch;
            if (!(ss >> back)) back = -1.0;
            const PlanetMacro* m = world_->system ? systemRenderer_->planets()->macro(world_->system->bodies[i].id) : nullptr;
            int want = -1;
            for (int e = 0; e < END_COUNT; e++)
                if (kind == riverEndName(e)) want = e;
            if (!m || want < 0) {
                LOGW("riverend: no macro map yet or unknown kind '%s'", kind.c_str());
            } else {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dquat q = b.orientation(world_->simTime);
                dvec3 sunDir;
                sys.irradiance(b.pos, &sunDir);
                dvec3 sb = glm::normalize(glm::inverse(q) * sunDir);
                std::vector<int> pick, any;
                for (size_t k = 0; k < m->mouths.size(); k++) {
                    if (m->mouths[k].end != want) continue;
                    any.push_back((int)k);
                    if (glm::dot(m->mouths[k].at, sb) > 0.35) pick.push_back((int)k);
                }
                if (pick.empty()) pick = any;
                if (pick.empty()) {
                    LOGW("riverend: none of kind %s", kind.c_str());
                } else {
                    std::sort(pick.begin(), pick.end(), [&](int a, int c) {
                        const RiverMouth &ma = m->mouths[a], &mc = m->mouths[c];
                        return std::max(ma.size, ma.width) > std::max(mc.size, mc.width);
                    });
                    const RiverMouth& rm = m->mouths[pick[std::min(rank, (int)pick.size() - 1)]];
                    if (glm::dot(rm.at, sb) < 0.35) {
                        // Only at night: move time on to when the sun is highest there.
                        double best = -2.0, bestT = 0.0;
                        for (int k = 0; k < 96; k++) {
                            double t = k * 1800.0;
                            double e = glm::dot(b.orientation(world_->simTime + t) * rm.at, sunDir);
                            if (e > best) {
                                best = e;
                                bestT = t;
                            }
                        }
                        world_->simTime += bestT;
                        q = b.orientation(world_->simTime);
                        LOGI("riverend: advanced %.1f h to daylight", bestT / 3600.0);
                    }
                    if (back < 0.0) back = std::max(0.5 * rm.size, 2000.0);
                    dvec3 at = glm::normalize(rm.at - rm.axis * (back / b.radius));
                    double h = systemRenderer_->surfaceHeight(*world_, i, at);
                    dvec3 dirW = q * at;
                    cam_.pos = sys.bodyPos(i) + dirW * (b.radius + std::max(h, 0.0) + alt);
                    dvec3 along = q * rm.axis;
                    double p = pitch * PI / 180.0;
                    lookAt(along * std::cos(p) + dirW * std::sin(p), &dirW);
                    attachToBody(i);
                    double lat = std::asin(std::clamp(rm.at.z, -1.0, 1.0)) * 180.0 / PI, lon = std::atan2(rm.at.y, rm.at.x) * 180.0 / PI;
                    LOGI("river end %s #%d of %d: width %.0f m, extent %.1f km, at lat %.2f lon %.2f, ground %.1f m", kind.c_str(), rank,
                         (int)pick.size(), rm.width, rm.size / 1000.0, lat, lon, h);
                    if (getenv("RIVER_MAP")) {
                        // Profile along the river through the end: ground, water, surface class.
                        double span = std::max((double)rm.size, 400.0) * 1.5;
                        for (int k = -12; k <= 12; k++) {
                            double dd = span * k / 12.0;
                            dvec3 d = glm::normalize(rm.at + rm.axis * (dd / b.radius));
                            double wl;
                            float cls;
                            double hh = m->height(d, &wl, 0.0f, 99, true, &cls);
                            LOGI("  %+8.0f m: ground %8.2f water %8.2f class %+.2f", dd, hh, wl, cls);
                        }
                        if (const char* cs = getenv("RIVER_CROSS")) {
                            // Cross-section this far along the axis (m, negative: upstream).
                            double along = atof(cs);
                            dvec3 c0 = glm::normalize(rm.at + rm.axis * (along / b.radius));
                            dvec3 across = glm::normalize(glm::cross(c0, rm.axis));
                            for (int k = -20; k <= 20; k++) {
                                dvec3 d = glm::normalize(c0 + across * (k * 40.0 / b.radius));
                                double wl;
                                float cls;
                                double hh = m->height(d, &wl, 0.0f, 99, true, &cls);
                                LOGI("  across %+5d m: ground %8.2f water %8.2f class %+.2f", k * 40, hh, wl, cls);
                            }
                        }
                    }
                }
            }
        } else if (cmd == "riverview") {
            // riverview <body> <rank> <altitude m> <pitch>: hover over a large river looking downstream
            int i, rank;
            double alt, pitch;
            ss >> i >> rank >> alt >> pitch;
            const PlanetMacro* m = world_->system ? systemRenderer_->planets()->macro(world_->system->bodies[i].id) : nullptr;
            if (m && !m->rivers.empty()) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dquat q = b.orientation(world_->simTime);
                // Rivers in daylight (sun well above the horizon), widest first.
                dvec3 sunDir;
                sys.irradiance(b.pos, &sunDir);
                dvec3 sb = glm::normalize(glm::inverse(q) * sunDir);
                std::vector<int> order;
                for (size_t k = 0; k < m->rivers.size(); k++)
                    if (glm::dot(m->rivers[k].p0, sb) > 0.35) order.push_back((int)k);
                if (order.empty())
                    for (size_t k = 0; k < m->rivers.size(); k++) order.push_back((int)k);
                std::sort(order.begin(), order.end(), [&](int a, int b) { return m->rivers[a].w0 > m->rivers[b].w0; });
                const RiverSeg& r = m->rivers[order[std::min(rank, (int)order.size() - 1)]];
                double h = systemRenderer_->surfaceHeight(*world_, i, r.p0);
                dvec3 dirW = q * r.p0;
                cam_.pos = sys.bodyPos(i) + dirW * (b.radius + std::max(h, 0.0) + alt);
                dvec3 along = q * glm::normalize(r.p1 - r.p0);
                double p = pitch * PI / 180.0;
                lookAt(along * std::cos(p) + dirW * std::sin(p), &dirW);
                attachToBody(i);
                LOGI("river width %.0f m level %.1f m, terrain %.1f m, s %.0f..%.0f m, meander %.0f m x %d half waves", r.w0, r.l0, h, r.s0, r.s1, r.meander, r.halfWaves);
                if (getenv("RIVER_MAP")) {
                    // ASCII map around the river: rows along it, columns across ('~' water, '#' island/land).
                    dvec3 along = glm::normalize(r.p1 - r.p0), acrossB = glm::normalize(glm::cross(r.p0, along));
                    double step = r.w0 / 16.0;
                    for (int y = 0; y < 40; y++) {
                        std::string line;
                        for (int x = -24; x <= 24; x++) {
                            dvec3 d = glm::normalize(r.p0 + (along * (y * step * 2.0) + acrossB * (x * step)) / b.radius);
                            double wl;
                            double hh = m->height(d, &wl);
                            line += hh < wl ? '~' : '#';
                        }
                        LOGI("map %s", line.c_str());
                    }
                }
            }
        } else if (cmd == "lodcheck") {
            // lodcheck <body> <lat> <lon>: detail height at several chunk texel sizes
            int i;
            double lat, lon;
            ss >> i >> lat >> lon;
            const PlanetMacro* m = world_->system ? systemRenderer_->planets()->macro(world_->system->bodies[i].id) : nullptr;
            if (m) {
                for (int k = 0; k < 6; k++) {
                    double la = (lat + k * 0.01) * PI / 180.0, lo = lon * PI / 180.0;
                    dvec3 d(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
                    vec4 a, b;
                    m->sample(d, a, b);
                    sh::OctaveSet o;
                    sh::computeOctaves(d, o);
                    std::string line;
                    for (float texel : {0.0f, 5.0f, 22.0f, 43.0f, 87.0f, 174.0f, 700.0f}) {
                        int kEnd = texel > 0 ? std::min(planetMaxOctave(m->shape.radius) + 1, (int)std::floor(std::log2(m->shape.radius / (2.0 * texel))) + 1)
                                             : planetMaxOctave(m->shape.radius) + 1;
                        float hd = sh::surfaceRelief(o, m->shape, a.x, b.z, b.y, 0.0f, kEnd, texel).x;
                        char buf[64];
                        snprintf(buf, sizeof buf, "t%.0f:%.1f ", texel, hd);
                        line += buf;
                    }
                    LOGI("lodcheck macro %.0f rough %.2f: %s", a.x, b.z, line.c_str());
                }
            }
        } else if (cmd == "groundmap") {
            // groundmap <body> <lat> <lon> <width km> <picture>: the ground there from above, as the CPU
            // computes it; logs its sharpest jumps and what they are made of
            int i;
            double lat, lon, km;
            std::string path;
            ss >> i >> lat >> lon >> km >> path;
            const PlanetMacro* m = world_->system ? systemRenderer_->planets()->macro(world_->system->bodies[i].id) : nullptr;
            if (m) {
                const int N = 240;
                const double R = m->shape.radius, step = km * 1000.0 / N / R;
                lat *= PI / 180.0;
                lon *= PI / 180.0;
                dvec3 c(std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)), e = glm::normalize(glm::cross(dvec3(0, 0, 1), c)), n = glm::cross(c, e);
                std::vector<float> h((size_t)N * N), w((size_t)N * N);
                auto dir = [&](int x, int y) { return glm::normalize(c + e * ((x - N / 2) * step) + n * ((N / 2 - y) * step)); };
                for (int y = 0; y < N; y++)
                    for (int x = 0; x < N; x++) {
                        double wl;
                        h[(size_t)y * N + x] = (float)m->height(dir(x, y), &wl);
                        w[(size_t)y * N + x] = (float)wl;
                    }
                std::vector<uint8_t> px((size_t)N * N * 3);
                struct Jump {
                    float d;
                    int x, y, dx, dy;
                };
                std::vector<Jump> jumps;
                for (int y = 1; y + 1 < N; y++)
                    for (int x = 1; x + 1 < N; x++) {
                        size_t k = (size_t)y * N + x;
                        for (int s = 0; s < 2; s++) {
                            // (The step here against those on both sides of it: slopes do not count.)
                            size_t o = s ? N : 1;
                            if (s ? y + 2 >= N : x + 2 >= N) continue;
                            float d = std::abs(h[k + o] - h[k]) - std::max(std::abs(h[k] - h[k - o]), std::abs(h[k + 2 * o] - h[k + o]));
                            if (d > 0.5f) jumps.push_back({d, x, y, s ? 0 : 1, s});
                        }
                        float light = std::clamp(0.7f + (h[k - 1] - h[k + 1] + h[k - N] - h[k + N]) * 0.5f / (float)(step * R), 0.25f, 1.2f), t = std::clamp(std::max(h[k], 0.0f) / 150.0f, 0.0f, 1.0f);
                        vec3 col = h[k] < w[k] ? glm::mix(vec3(0.35f, 0.65f, 0.8f), vec3(0.05f, 0.15f, 0.4f), std::clamp((w[k] - h[k]) / 40.0f, 0.0f, 1.0f)) : glm::mix(vec3(0.35f, 0.55f, 0.3f), vec3(0.75f, 0.68f, 0.5f), t) * light;
                        for (int q = 0; q < 3; q++) px[k * 3 + q] = (uint8_t)(std::clamp(col[q], 0.0f, 1.0f) * 255.0f);
                    }
                stbi_write_png(path.c_str(), N, N, 3, px.data(), N * 3);
                std::sort(jumps.begin(), jumps.end(), [](const Jump& a, const Jump& b) { return a.d > b.d; });
                LOGI("saved %s: %zu jumps", path.c_str(), jumps.size());
                for (size_t k = 0, shown = 0; k < jumps.size() && shown < 3; k += std::max<size_t>(jumps.size() / 40, 1), shown++) {
                    const Jump& j = jumps[k];
                    dvec3 a = dir(j.x, j.y), b = dir(j.x + j.dx, j.y + j.dy);
                    LOGI("  jump of %.1f m at pixel %d %d", j.d, j.x, j.y);
                    LOGI("    here:  %s", m->explain(a).c_str());
                    LOGI("    there: %s", m->explain(b).c_str());
                }
            }
        } else if (cmd == "map") {
            // map <body> <view 0..8> [zoom lat lon] | map off: the map window
            std::string first;
            ss >> first;
            if (first == "off") map_.visible = false;
            else if (int i = atoi(first.c_str()); world_->system && i >= 0 && i < (int)world_->system->bodies.size() && WorldMap::mappable(world_->system->bodies[i])) {
                double zoom, lat, lon;
                mapBody_ = world_->system->bodies[i].id;
                map_.visible = true;
                ss >> map_.view;
                if (ss >> zoom >> lat >> lon) mapLook_ = {zoom, lat, lon}, mapLookIn_ = 2;
            }
        } else if (cmd == "system") {
            // system <on|off|whole> | system focus <body> [span AU] | system tilt <yaw> <pitch>: the system view
            std::string what;
            ss >> what;
            if (what == "off") systemMap_.visible = false;
            else if (world_->system) {
                systemMap_.visible = true;
                double x = 0, y = 0;
                if (what == "whole") systemMap_.whole();
                else if (what == "focus" && ss >> x) {
                    int i = std::clamp((int)x, 0, (int)world_->system->bodies.size() - 1);
                    ss >> y;
                    Selection s;
                    s.kind = Selection::BodyK;
                    s.id = world_->system->bodies[i].id;
                    s.body = i;
                    select(s);
                    systemMap_.focus(s.id, y * AU);
                } else if (what == "tilt" && ss >> x >> y) systemMap_.tilt(x, y);
            }
        } else if (cmd == "labels") {
            int u;
            ss >> u;
            showLabels_ = u != 0;
        } else if (cmd == "cursor") {
            // cursor <x> <y> [click|double|wheel N|left DX DY|right DX DY]: point at a place of the window, and
            // click, turn the wheel or drag there (for tests: these are events like those of a real mouse, which
            // is left alone but takes over when it moves)
            float x, y, dx = 0, dy = 0;
            std::string what;
            ss >> x >> y >> what >> dx >> dy;
            cursorX_ = x;
            cursorY_ = y;
            cursorHeld_ = 90;
            const SDL_WindowID win = SDL_GetWindowID(window_);
            auto move = [&](float px, float py, float rx, float ry, SDL_MouseButtonFlags held) {
                SDL_Event e{};
                e.type = SDL_EVENT_MOUSE_MOTION;
                e.motion.windowID = win, e.motion.state = held;
                e.motion.x = px, e.motion.y = py, e.motion.xrel = rx, e.motion.yrel = ry;
                hands_.push_back(e);
            };
            auto button = [&](int which, bool down, float px, float py, int clicks) {
                SDL_Event e{};
                e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                e.button.windowID = win, e.button.button = (Uint8)which, e.button.down = down, e.button.clicks = (Uint8)clicks;
                e.button.x = px, e.button.y = py;
                hands_.push_back(e);
            };
            move(x, y, 0, 0, 0);
            move(x, y, 0, 0, 0);
            if (what == "click" || what == "double")
                for (int k = 1; k <= (what == "double" ? 2 : 1); k++) button(SDL_BUTTON_LEFT, true, x, y, k), button(SDL_BUTTON_LEFT, false, x, y, k);
            else if (what == "wheel") {
                for (int k = 0; k < std::abs((int)dx); k++) {
                    SDL_Event e{};
                    e.type = SDL_EVENT_MOUSE_WHEEL;
                    e.wheel.windowID = win, e.wheel.y = dx > 0 ? 1.0f : -1.0f, e.wheel.mouse_x = x, e.wheel.mouse_y = y;
                    hands_.push_back(e);
                }
            } else if (what == "left" || what == "right") {
                const int which = what == "left" ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
                button(which, true, x, y, 1);
                for (int k = 1; k <= 10; k++) move(x + dx * k / 10, y + dy * k / 10, dx / 10, dy / 10, SDL_BUTTON_MASK(which));
                button(which, false, x + dx, y + dy, 1);
            }
        } else if (cmd == "key") {
            // key <name>: press a key (for tests: as a real one, so that it goes where real ones go)
            std::string name;
            std::getline(ss >> std::ws, name);
            SDL_Event e{};
            e.key.windowID = SDL_GetWindowID(window_);
            e.key.key = SDL_GetKeyFromName(name.c_str());
            e.key.scancode = SDL_GetScancodeFromKey(e.key.key, nullptr);
            for (bool down : {true, false}) {
                e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                e.key.down = down;
                hands_.push_back(e);
            }
        } else if (cmd == "state") {
            // state: what is open, selected and going on, into the log
            const bool body = sel_.kind == Selection::BodyK && world_->system && world_->system->findById(sel_.id) >= 0;
            LOGI("state: system view %s, map %s, help %s, labels %d, %s, going there %d, warp %g%s, keyboard %s", systemMap_.visible ? "open" : "closed", map_.visible ? "open" : "closed", showHelp_ ? "open" : "closed", showLabels_,
                 body ? ("selected " + world_->system->bodies[world_->system->findById(sel_.id)].name).c_str() : sel_.kind == Selection::None ? "nothing selected" : "something else selected", travel_.active, world_->timeWarp,
                 world_->paused ? " paused" : "", ImGui::GetIO().WantCaptureKeyboard ? "wanted by the panels" : "free");
            if (world_->system) LOGI("state: day %.3f, %d steps of %.0f s in this frame", world_->simTime / 86400.0, world_->system->lastSteps, world_->system->stepLength());
            if (world_->system && camFrameId_) {
                const int bi = world_->system->findById(camFrameId_);
                dvec3 sun;
                if (bi >= 0 && world_->system->irradiance(world_->system->bodies[bi].pos, &sun) > 0.0) {
                    const dvec3 up = glm::normalize(cam_.pos - world_->system->bodyPos(bi)), v = glm::inverse(cam_.orient) * sun, f = cam_.orient * dvec3(0, 0, -1);
                    LOGI("state: looking %.1f deg up, sun %.1f deg high, %.1f deg to the right and %.1f up in the view", std::asin(glm::dot(f, up)) * 180.0 / PI, std::asin(glm::dot(sun, up)) * 180.0 / PI,
                         std::atan2(v.x, -v.z) * 180.0 / PI, std::asin(v.y) * 180.0 / PI);
                }
            }
        } else if (cmd == "noon") {
            // noon <body> <lat> <lon>: move time on to when the sun stands highest there
            int i;
            double lat, lon;
            ss >> i >> lat >> lon;
            if (world_->system) {
                const Body& b = world_->system->bodies[i];
                lat *= PI / 180.0;
                lon *= PI / 180.0;
                dvec3 d(std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)), sunDir;
                world_->system->irradiance(b.pos, &sunDir);
                double best = -2.0, bestT = 0.0, day = std::min(std::abs(b.rotPeriod), 40.0 * 86400.0);
                for (int k = 0; k < 96; k++) {
                    double t = day * k / 96.0, e = glm::dot(b.orientation(world_->simTime + t) * d, sunDir);
                    if (e > best) best = e, bestT = t;
                }
                for (double step = day / 192.0; step > 0.5; step *= 0.5)
                    for (double t : {bestT - step, bestT + step})
                        if (double e = glm::dot(b.orientation(world_->simTime + t) * d, sunDir); e > best) best = e, bestT = t;
                world_->simTime += bestT;
            }
        } else if (cmd == "seams") {
            // seams <body> [how many to show]: do the chunks on screen meet along their edges?
            int i, show = 5;
            ss >> i;
            if (!(ss >> show)) show = 5;
            if (world_->system) systemRenderer_->planets()->checkSeams(world_->system->bodies[i], show);
        } else if (cmd == "riverlevels") {
            // riverlevels <body> [samples]: does the water of the rivers stand above the land beside it?
            int i, count = 800;
            ss >> i;
            if (!(ss >> count)) count = 800;
            const PlanetMacro* m = world_->system ? systemRenderer_->planets()->macro(world_->system->bodies[i].id) : nullptr;
            if (m && !m->rivers.empty()) {
                const double R = m->shape.radius;
                struct Bad {
                    double drop;
                    dvec3 at;
                    float level, w;
                    int kind;
                    double edge;
                };
                std::vector<Bad> bad;
                std::vector<double> depth; // of the valley, against the land without the river
                const double limits[] = {0.3, 1.0, 3.0, 10.0, 30.0};
                int over[5] = {0}, overEdge[5] = {0}, n = 0;
                for (int k = 0; k < count; k++) {
                    const RiverSeg& r = m->rivers[(size_t)((double)k / count * m->rivers.size())];
                    if (r.kind == RIVER_DELTA || r.kind == RIVER_WETLAND) continue;
                    dvec3 mid = glm::normalize(r.p0 + r.p1);
                    int f;
                    double a, b;
                    sphereToCube(mid, f, a, b);
                    dvec3 c = cubeToSphere(f, a, b);
                    std::vector<GpuRiverSeg> g;
                    double s = 200.0 / R;
                    m->chunkRivers(f, a - s, a + s, b - s, b + s, 0.0, c, R, g, 25.0);
                    // The bit of channel nearest to the middle.
                    double best = 1e30;
                    GpuRiverSeg bit{};
                    for (const GpuRiverSeg& q : g) {
                        double d = glm::length(dvec3(vec3(q.a) + vec3(q.b)) * 0.5);
                        if (d < best && std::abs(q.a.w - q.b.w) < 50.0f) best = d, bit = q;
                    }
                    if (best * R > 4000.0) continue;
                    dvec3 at = glm::normalize(c + dvec3(vec3(bit.a) + vec3(bit.b)) * 0.5);
                    dvec3 along = glm::normalize(dvec3(vec3(bit.b) - vec3(bit.a))), across = glm::normalize(glm::cross(at, along));
                    float w = (bit.a.w + bit.b.w) * 0.5f, level = (bit.lv.x + bit.lv.y) * 0.5f;
                    double drop = 0.0, edge = 0.0;
                    for (int side = -1; side <= 1; side += 2)
                        for (double x : {3.0, 20.0, 60.0, 150.0, 400.0, 900.0}) {
                            double wl, h = m->height(glm::normalize(at + across * (side * (w * 0.55 + x) / R)), &wl);
                            double d = level - std::max(h, wl);
                            drop = std::max(drop, d);
                            if (x < 30.0) edge = std::max(edge, d);
                        }
                    n++;
                    depth.push_back(m->height(at, nullptr, 0.0f, 99, false) - level);
                    for (int l = 0; l < 5; l++) over[l] += drop > limits[l], overEdge[l] += edge > limits[l];
                    if (drop > 0.3) bad.push_back({drop, at, level, w, r.kind, edge});
                }
                LOGI("riverlevels: %d places; land within 1 km lower than the water by 0.3/1/3/10/30 m: %d %d %d %d %d; right at the bank: %d %d %d %d %d", n, over[0], over[1],
                     over[2], over[3], over[4], overEdge[0], overEdge[1], overEdge[2], overEdge[3], overEdge[4]);
                {
                    // Along lines across the lakes: where the water ends, does land rise there?
                    int shores = 0, walls = 0;
                    double worst = 0.0;
                    dvec3 worstAt(0, 0, 1);
                    Rng g(77);
                    for (int tries = 0, lines = 0; tries < 60000 && lines < 80; tries++) {
                        dvec3 p = glm::normalize(dvec3(g.range(-1, 1), g.range(-1, 1), g.range(-1, 1))), e = glm::normalize(glm::cross(p, dvec3(g.range(-1, 1), g.range(-1, 1), g.range(-1, 1))));
                        vec4 a, b;
                        m->sample(p, a, b);
                        if (a.z < 0.1f || a.z > 0.6f || a.x < 0.0f) continue;
                        lines++;
                        double lastW = -1e9, lastH = 0.0;
                        for (int k = -150; k <= 150; k++) {
                            dvec3 d = glm::normalize(p + e * (k * 200.0 / R));
                            double w, h = m->height(d, &w, 0.0f, 99, false);
                            if (k > -150 && (h < w) != (lastH < lastW)) {
                                // (Between two looks 200 m apart, the land may slope a little.)
                                double water = std::max(h < w ? w : -1e9, lastH < lastW ? lastW : -1e9), land = h < w ? lastH : h;
                                shores++;
                                if (water - land > 5.0) walls++;
                                if (water - land > worst) worst = water - land, worstAt = d;
                            }
                            lastW = w;
                            lastH = h;
                        }
                    }
                    LOGI("  shores of lakes: %d looked at, %d end in a wall, at worst %.1f m at lat %.4f lon %.4f", shores, walls, worst, std::asin(worstAt.z) * 180.0 / PI,
                         std::atan2(worstAt.y, worstAt.x) * 180.0 / PI);
                }
                std::sort(depth.begin(), depth.end());
                if (n) LOGI("  valley depth: 10%% %.0f m, half %.0f m, 90%% %.0f m, deepest %.0f m", depth[n / 10], depth[n / 2], depth[n * 9 / 10], depth[n - 1]);
                std::sort(bad.begin(), bad.end(), [](const Bad& a, const Bad& b) { return a.edge > b.edge; });
                for (size_t k = 0; k < std::min<size_t>(bad.size(), 6); k++)
                    LOGI("  bank %.1f m, land %.1f m lower at lat %.4f lon %.4f: level %.1f width %.0f kind %d", bad[k].edge, bad[k].drop, std::asin(bad[k].at.z) * 180.0 / PI,
                         std::atan2(bad[k].at.y, bad[k].at.x) * 180.0 / PI, bad[k].level, bad[k].w, bad[k].kind);
            }
        } else if (cmd == "validate") {
            int i;
            ss >> i;
            if (world_->system) systemRenderer_->planets()->validate(world_->system->bodies[i]);
        } else if (cmd == "profile") {
            // profile <body> <lat> <lon> <length km>: log terrain heights along a line
            int i;
            double lat, lon, len;
            ss >> i >> lat >> lon >> len;
            const PlanetMacro* m = world_->system ? systemRenderer_->planets()->macro(world_->system->bodies[i].id) : nullptr;
            if (m) {
                double R = world_->system->bodies[i].radius;
                std::string line;
                for (int k = 0; k <= 40; k++) {
                    double la = lat * PI / 180.0, lo = lon * PI / 180.0 + (len * 1000.0 / R) * k / 40.0 / std::cos(la);
                    dvec3 d(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
                    vec4 a, b;
                    m->sample(d, a, b);
                    char buf[64];
                    snprintf(buf, sizeof buf, "%.0f(%.0f,r%.2f) ", m->height(d), a.x, b.z);
                    line += buf;
                }
                LOGI("profile: %s", line.c_str());
            }
        } else if (cmd == "select") {
            int i;
            ss >> i;
            if (world_->system && i >= 0 && i < (int)world_->system->bodies.size()) {
                Selection s;
                s.kind = Selection::BodyK;
                s.id = world_->system->bodies[i].id;
                s.body = i;
                select(s);
            }
        } else if (cmd == "goto") startGoto();
        else if (cmd == "ship") toggleShip();
        else if (cmd == "circularize") circularize();
        else if (cmd == "nearstar") {
            // nearstar <k>: select the k-th nearest reasonably bright star (not the current system)
            int k;
            ss >> k;
            if (world_->host) {
                dvec3 camLy = world_->host->toLocalLy(cam_.pos);
                std::vector<std::pair<double, const StarDesc*>> list;
                for (auto& sec : world_->stars.sectors())
                    for (auto& st : sec->stars) {
                        if (st.lum < 0.2f) continue;
                        if (world_->system && world_->system->star.id == st.id) continue;
                        list.push_back({glm::length(st.posLy - camLy), &st});
                    }
                std::sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.first < b.first; });
                if (k < (int)list.size()) {
                    Selection sl;
                    sl.kind = Selection::StarK;
                    sl.id = list[k].second->id;
                    sl.star = *list[k].second;
                    select(sl);
                    LOGI("selected star %s (%s) at %.2f ly", sl.star.name().c_str(), sl.star.spectralClass().c_str(), list[k].first);
                }
            }
        } else if (cmd == "wait_travel") {
            if (travel_.active) {
                script_.push_front("wait_travel");
                scriptWait_ = 5;
            }
        }
        else if (cmd == "debug") {
            int d;
            ss >> d;
            if (systemRenderer_->planets()) systemRenderer_->planets()->debugMode = d;
        }
        else if (cmd == "fly") {
            // fly <x> <y> <z> <frames>: hold movement keys (x right, y up, z back) for a number of frames
            ss >> scriptMove_.x >> scriptMove_.y >> scriptMove_.z >> scriptMoveFrames_;
        } else if (cmd == "lod") {
            // lod <pixels>: terrain chunk split threshold
            float px;
            ss >> px;
            if (systemRenderer_ && systemRenderer_->planets()) systemRenderer_->planets()->lodPixels = px;
        } else if (cmd == "settings") {
            int u;
            ss >> u;
            showSettings_ = u != 0;
        } else if (cmd == "orbits") {
            int u;
            ss >> u;
            systemRenderer_->showOrbits = u != 0;
        } else if (cmd == "shadows") {
            // shadows <0..3>: 1 terrain, 2 clouds
            int u;
            ss >> u;
            systemRenderer_->planets()->terrainShadows = (u & 1) != 0;
            systemRenderer_->planets()->cloudShadows = (u & 2) != 0;
        } else if (cmd == "fineclouds") {
            int on;
            ss >> on;
            systemRenderer_->planets()->fineClouds = on != 0;
        } else if (cmd == "highclouds") {
            int u;
            ss >> u;
            systemRenderer_->planets()->highClouds = u != 0;
        } else if (cmd == "compact") {
            // compact <bh|ns|centre> <k> [disk]: jump to the k-th nearest black hole or neutron star
            // (of those with "disk", "jet" or "bare"), or to the heart of the galaxy
            std::string kind, need;
            int k = 0;
            ss >> kind >> k >> need;
            StarDesc s;
            bool ok = false;
            if (kind == "centre") ok = world_->host.has_value(), s = ok ? galacticCentre(*world_->host) : s;
            else
                for (int j = 0, seen = 0; findCompact(kind == "bh" ? StarKind::BlackHole : StarKind::NeutronStar, j, s); j++) {
                    compact::Spec c = compact::spec(s.id, kind == "bh", s.mass);
                    if (need == "disk" && c.diskOuter <= 0) continue;
                    if (need == "bare" && c.diskOuter > 0) continue;
                    if (need == "jet" && (c.jet <= 0 || c.diskOuter <= 0)) continue;
                    if (seen++ == k) { ok = true; break; }
                }
            if (ok) {
                cam_.pos = world_->host->fromLocalLy(s.posLy) + dvec3(1e13, 0, 0);
                world_->activateSystem(s);
                const Body& b = world_->system->bodies[0];
                double M = compact::gravRadius(b.mass);
                LOGI("compact %s: %s, %.4g M_sun, spin %.3f, radius %.1f M, disk %.1f..%.4g M, %.2g Eddington, light %.3g L_sun, jet %.2g", kind.c_str(),
                     b.name.c_str(), b.mass / M_SUN, b.spin, b.radius / M, b.diskInner / M, b.diskOuter / M, b.eddington, b.luminosity / L_SUN, b.jet);
                Selection sl;
                sl.kind = Selection::BodyK;
                sl.id = b.id;
                sl.body = 0;
                select(sl);
                compactView(0, 60.0, 12.0, 0.0);
            } else LOGW("compact: none found");
        } else if (cmd == "twister") {
            // twister <tornado|spout|devil|none> <distance m> <EF>: one ahead of the camera (testing)
            std::string kind;
            double d = 3000, ef = 3;
            ss >> kind >> d >> ef;
            auto k = kind == "spout" ? weather::Vortex::Waterspout : kind == "devil" ? weather::Vortex::DustDevil : weather::Vortex::Tornado;
            systemRenderer_->planets()->forceTwister(k, d, kind == "none" ? -1.0 : ef);
        } else if (cmd == "storm") {
            // storm <distance m> <age 0..1> [power 0..1]: a thunderstorm ahead of the camera at that point of its life
            double d = 40000, age = 0.45, power = 1.0;
            ss >> d >> age >> power;
            int bi = world_->system ? world_->system->findById(camFrameId_) : -1;
            if (bi >= 0) {
                const Body& b = world_->system->bodies[bi];
                dquat qi = glm::inverse(b.orientation(world_->simTime));
                dvec3 up = glm::normalize(qi * (cam_.pos - world_->system->bodyPos(bi))), f = qi * (cam_.orient * dvec3(0, 0, -1));
                f = glm::normalize(f - up * glm::dot(f, up));
                systemRenderer_->planets()->forceStorm(b, glm::normalize(up + f * (d / b.radius)), world_->simTime, age, power);
            } else LOGW("storm: not near a planet");
        } else if (cmd == "stormaim") {
            // stormaim <distance m> <altitude m> <pitch>: stand that far from the best of the storms around, on its sunny
            // side where the sky is clearest
            double dist, alt, pitch;
            ss >> dist >> alt >> pitch;
            int bi = world_->system ? world_->system->findById(camFrameId_) : -1;
            PlanetRenderer* pr = systemRenderer_->planets();
            const PlanetRenderer::Storm* best = nullptr;
            double bestS = -1e9;
            for (auto& s : pr->storms()) {
                double a = s.age(world_->simTime), q = s.power - std::abs(a - 0.5) * 3.0 + (s.anvil ? 1.0 : 0.0);
                if (q > bestS) bestS = q, best = &s;
            }
            if (bi < 0 || !best) LOGW("stormaim: no storm around");
            else {
                const Body& b = world_->system->bodies[bi];
                dquat q = b.orientation(world_->simTime);
                dvec3 at = best->at(world_->simTime, b.radius), sun;
                world_->system->irradiance(b.pos, &sun);
                sun = glm::normalize(glm::inverse(q) * sun);
                dvec3 e1 = glm::normalize(glm::cross(dvec3(0, 0, 1), at)), e2 = glm::cross(at, e1);
                std::vector<vec3> dirs;
                for (int k = 0; k < 24; k++)
                    for (int j = 1; j <= 3; j++) {
                        double az = k * PI / 12.0;
                        dirs.push_back(vec3(glm::normalize(at + (e1 * std::cos(az) + e2 * std::sin(az)) * (dist * j / 3.0 / b.radius))));
                    }
                std::vector<vec4> w;
                pr->probeWeather(b, dirs, w);
                double top = -1e9;
                dvec3 pos(dirs[2]); // (if the weather is not known yet)
                for (int k = 0; k < 24 && w.size() == dirs.size(); k++) {
                    dvec3 d(dirs[k * 3 + 2]), side = glm::normalize(d - at * glm::dot(d, at));
                    double score = 0.8 * glm::dot(side, sun) - w[k * 3].x * 0.4 - w[k * 3 + 1].x * 1.2 - w[k * 3 + 2].x * 1.6;
                    if (score > top) top = score, pos = d;
                }
                LOGI("stormaim: %s storm, age %.2f, power %.2f, tower %.1f km across, lat %.2f lon %.2f", best->stage(world_->simTime), best->age(world_->simTime), best->power,
                     2.0 * best->look(world_->simTime).radius / 1000.0, std::asin(at.z) * 180.0 / PI, std::atan2(at.y, at.x) * 180.0 / PI);
                double ground = systemRenderer_->surfaceHeight(*world_, bi, pos), p = pitch * PI / 180.0;
                dvec3 up = q * pos, look = q * glm::normalize(at - pos * glm::dot(at, pos));
                cam_.pos = world_->system->bodyPos(bi) + up * (b.radius + ground + alt);
                lookAt(look * std::cos(p) + up * std::sin(p), &up);
                attachToBody(bi);
            }
        } else if (cmd == "findtwister") {
            // findtwister <body> <tornado|spout|devil> <distance m> <altitude m> [tries]: let the weather move on, two
            // hours at a time, until the dice bring one in daylight, and stand that far from the strongest
            int i, tries = 40;
            std::string kind;
            double dist, alt;
            ss >> i >> kind >> dist >> alt >> tries;
            auto k = kind == "spout" ? weather::Vortex::Waterspout : kind == "devil" ? weather::Vortex::DustDevil : weather::Vortex::Tornado;
            StarSystem& sys = *world_->system;
            const Body& b = sys.bodies[i];
            dvec3 sun;
            sys.irradiance(b.pos, &sun);
            bool found = false;
            // (The weather map holds for the next half an hour or so.)
            for (double t = 0; t < 1800.0 && !found; t += 300.0) {
                dvec3 sunB = glm::normalize(glm::inverse(b.orientation(world_->simTime + t)) * sun);
                auto list = systemRenderer_->planets()->findTwisters(b, sunB, world_->simTime + t, k, nullptr);
                for (auto& w : list) {
                    if (w.grow < 0.6) continue;
                    world_->simTime += t;
                    systemRenderer_->planets()->holdTwister(b, w);
                    LOGI("findtwister: EF%.1f on day %.2f, lat %.2f lon %.2f, %.0f m across, %.0f m tall", w.ef, world_->simTime / 86400.0,
                         std::asin(w.dirB.z) * 180.0 / PI, std::atan2(w.dirB.y, w.dirB.x) * 180.0 / PI, w.r0 * 2.0, w.height);
                    // From the side of the sun, so that it is lit.
                    dvec3 s = glm::normalize(sunB - w.dirB * glm::dot(sunB, w.dirB));
                    dvec3 at = glm::normalize(w.dirB + s * (dist / b.radius));
                    dquat q = b.orientation(world_->simTime);
                    double h = systemRenderer_->surfaceHeight(*world_, i, at);
                    dvec3 up = q * at;
                    cam_.pos = sys.bodyPos(i) + up * (b.radius + h + alt);
                    dvec3 look = q * (w.dirB * (w.foot + w.height * 0.4)) - up * (b.radius + h + alt);
                    lookAt(look, &up);
                    attachToBody(i);
                    found = true;
                    break;
                }
            }
            if (!found && tries > 0) {
                std::ostringstream o;
                o << "findtwister " << i << " " << kind << " " << dist << " " << alt << " " << tries - 1;
                script_.push_front(o.str());
                script_.push_front("wait 14"); // for the new weather map
                script_.push_front("advance 7200");
            } else if (!found) LOGW("findtwister: none");
        } else if (cmd == "season") {
            // season <body> <phase>: go on to that time of the year (0 northern spring, 0.25 summer, 0.5 autumn, 0.75 winter)
            int i;
            double phase;
            ss >> i >> phase;
            weather::Season se = weather::season(*world_->system, i);
            double left = std::fmod(phase - se.phase + 2.0, 1.0);
            if (se.year <= 0 || left < 0.004 || left > 0.985) LOGI("season: tilt %.1f deg, year %.1f days, now at %.2f", se.tilt * 180.0 / PI, se.year / 86400.0, se.phase);
            else {
                // (A few weeks a frame: the bodies are moved in small steps, only so many at a time.)
                world_->simTime += std::min(left * se.year, 20.0 * 86400.0);
                std::ostringstream o;
                o << "season " << i << " " << phase;
                script_.push_front(o.str());
                scriptWait_ = 1;
            }
        } else if (cmd == "airstats") {
            // airstats <body>: how the weather differs with what the air has crossed (checks the model)
            int i;
            ss >> i;
            const Body& b = world_->system->bodies[i];
            PlanetRenderer* pr = systemRenderer_->planets();
            const PlanetMacro* mac = pr->macro(b.id);
            std::vector<vec3> dirs;
            for (int y = 0; y < 180; y++) {
                double la = (y + 0.5 - 90.0) * PI / 180.0;
                int n = std::max((int)(360.0 * std::cos(la)), 1);
                for (int x = 0; x < n; x++) {
                    double lo = 2.0 * PI * x / n;
                    dirs.push_back(vec3((float)(std::cos(la) * std::cos(lo)), (float)(std::cos(la) * std::sin(lo)), (float)std::sin(la)));
                }
            }
            std::vector<vec4> w, hi;
            std::vector<PlanetRenderer::AirProbe> air;
            if (!mac || !pr->probeWeather(b, dirs, w, &hi, &air)) LOGW("airstats: no weather yet");
            else {
                struct Bin { const char* name; int n = 0; double cover = 0, type = 0, rain = 0, storm = 0, rh = 0, T = 0; };
                Bin bins[] = {{"all land"}, {"land, air risen > 500 m"}, {"land, air sunk > 500 m"}, {"land, neither"}, {"all sea"}, {"sea above 26 C"}, {"sea 10..26 C"}, {"sea below 10 C"},
                              {"sea, colder air above"}, {"sea, warmer air above"}};
                for (size_t k = 0; k < dirs.size(); k++) {
                    const auto& a = air[k];
                    auto add = [&](int j) {
                        Bin& q = bins[j];
                        q.n++, q.cover += w[k].x, q.type += w[k].y, q.rain += w[k].z, q.storm += w[k].w, q.rh += a.air.y, q.T += a.air.x;
                    };
                    if (a.air.z < 0.5f) {
                        add(0);
                        add(a.past.x > 500 && a.past.y < 200 ? 1 : a.past.y > 500 && a.past.x < 200 ? 2 : 3);
                    } else {
                        add(4);
                        add(a.air.w > 26 ? 5 : a.air.w > 10 ? 6 : 7);
                        if (a.past.z > 0.6f) add(8);
                        if (a.past.w > 0.6f) add(9);
                    }
                }
                for (Bin& q : bins)
                    if (q.n) LOGI("airstats %-24s %6d places: cover %.2f, type %.2f, rain %.3f, thunder %.3f, humidity %.0f%%, air %.1f C", q.name, q.n, q.cover / q.n, q.type / q.n,
                                  q.rain / q.n, q.storm / q.n, 100.0 * q.rh / q.n, q.T / q.n);
                // What falls from which clouds.
                struct Kind { const char* name; float lo, hi; int n = 0, wet = 0; double rain = 0; };
                Kind kinds[] = {{"stratus", 0.0f, 0.1f}, {"stratocumulus", 0.1f, 0.3f}, {"cumulus", 0.3f, 0.6f}, {"towering cumulus", 0.6f, 0.82f}, {"cumulonimbus", 0.82f, 1.01f}, {"nimbostratus", -1.0f, -1.0f}};
                for (const vec4& q : w) {
                    if (q.x < 0.12f) continue;
                    bool nimbo = q.z > 0.25f && q.x > 0.75f && q.y < 0.6f;
                    for (Kind& k : kinds)
                        if (nimbo ? k.lo < 0.0f : q.y >= k.lo && q.y < k.hi) {
                            k.n++;
                            k.wet += q.z > 0.08f;
                            k.rain += q.z;
                            break;
                        }
                }
                for (Kind& k : kinds)
                    if (k.n) LOGI("airstats clouds %-18s %6d places, rain or snow from %.0f%% of them, %.3f on average", k.name, k.n, 100.0 * k.wet / k.n, k.rain / k.n);
                double ea, eb, wa, fa, fb;
                weather::epochs(world_->simTime, ea, eb, wa, fa, fb);
                for (int set = 0; set < 2; set++) {
                    weather::Cyclone cs[weather::CYCLONES];
                    weather::cyclones(b, set ? eb : ea, world_->simTime, cs);
                    for (int k = 0; k < weather::CYCLONES; k++) {
                        double la = std::asin(cs[k].center.z), an = weather::zonalOmega(b, la) * (set ? fb : fa) * weather::PERIOD;
                        dvec3 c(cs[k].center);
                        dvec3 now(c.x * std::cos(an) - c.y * std::sin(an), c.x * std::sin(an) + c.y * std::cos(an), c.z);
                        vec2 sea = mac->sea(now);
                        LOGI("airstats %s at lat %.0f lon %.0f: strength %.2f, winds %.0f m/s, %.0f%% water of %.1f C", k >= 5 ? "tropical storm" : "depression", la * 180.0 / PI,
                             std::atan2(now.y, now.x) * 180.0 / PI, cs[k].strength, cs[k].vmax, sea.x * 100.0, sea.y);
                    }
                }
                if (const weather::Season* se = pr->season(b.id))
                    for (int d = -75; d <= 75; d += 25) {
                        vec4 a = se->at(d * PI / 180.0);
                        LOGI("airstats season at lat %d: land %+.1f C, sea %+.1f C, lakes %+.1f C, trend %+.2f", d, a.x, a.y, a.z, a.w);
                    }
            }
        } else if (cmd == "oroview") {
            // oroview <body> <windward|lee|fog|peak|lake|woods> <distance m> <altitude m> <pitch>: high mountains in the wind, seen from
            // the side the wind comes from or goes to; or a valley at sunrise; or a summit in the clouds
            int i;
            std::string kind;
            double dist, alt, pitch;
            ss >> i >> kind >> dist >> alt >> pitch;
            const Body& b = world_->system->bodies[i];
            PlanetRenderer* pr = systemRenderer_->planets();
            const PlanetMacro* mac = pr->macro(b.id);
            dvec3 sun;
            world_->system->irradiance(b.pos, &sun);
            dquat q = b.orientation(world_->simTime);
            dvec3 sunB = glm::normalize(glm::inverse(q) * sun);
            std::vector<vec3> dirs;
            for (int k = 0; k < 40000; k++) {
                double z = 1.0 - 2.0 * (k + 0.5) / 40000.0, a = k * 2.399963, c = std::sqrt(1.0 - z * z);
                dvec3 d(c * std::cos(a), c * std::sin(a), z);
                double up = glm::dot(d, sunB);
                dvec3 later(sunB.x * std::cos(0.05) + sunB.y * std::sin(0.05), -sunB.x * std::sin(0.05) + sunB.y * std::cos(0.05), sunB.z); // (it goes west)
                bool ok = kind == "fog" ? up > 0.1 && up < 0.2 && glm::dot(d, later) > up : up > 0.35;
                if (ok && std::abs(z) < 0.93) dirs.push_back(vec3(d));
            }
            std::vector<vec4> w;
            std::vector<PlanetRenderer::AirProbe> air;
            if (mac && kind == "woods") {
                // Wooded hills of the northern middle latitudes, the same whatever the time, at noon.
                double best = -1e9;
                dvec3 at(0, 0, 1);
                for (int k = 0; k < 40000; k++) {
                    double z = 1.0 - 2.0 * (k + 0.5) / 40000.0, a = k * 2.399963, c = std::sqrt(1.0 - z * z);
                    if (z < 0.5 || z > 0.85) continue;
                    dvec3 d(c * std::cos(a), c * std::sin(a), z);
                    vec4 r = mac->relief(d);
                    if (r.x <= 80.0f || mac->sea(d).x >= 0.1f) continue;
                    double s = r.y + std::min(r.w / 800.0, 1.0);
                    if (s <= best) continue;
                    s -= std::abs(r.z - 6.5e-3 * (mac->height(d, nullptr, 500.0f, 99, false) - r.x) - 7.5) * 0.12; // (as warm as it is up there)
                    if (s > best) best = s, at = d;
                }
                double ahead = std::atan2(sunB.y, sunB.x) - std::atan2(at.y, at.x);
                world_->simTime += std::fmod(ahead / (2.0 * PI) + 2.05, 1.0) * std::abs(b.rotPeriod);
                vec4 r = mac->relief(at), se = pr->season(b.id)->at(std::asin(at.z));
                LOGI("oroview woods: lat %.1f lon %.1f, mean %.1f C, now %+.1f C (trend %+.2f), moisture %.2f", std::asin(at.z) * 180.0 / PI, std::atan2(at.y, at.x) * 180.0 / PI, r.z, se.x, se.w, r.y);
                std::ostringstream o;
                o << "surface " << i << " " << alt << " " << std::asin(at.z) * 180.0 / PI << " " << std::atan2(at.y, at.x) * 180.0 / PI << " " << pitch;
                script_.push_front(o.str());
            } else if (!mac || !pr->probeWeather(b, dirs, w, nullptr, &air)) LOGW("oroview: no weather yet");
            else {
                double best = -1e9;
                size_t at = 0;
                for (size_t k = 0; k < dirs.size(); k++) {
                    vec4 r = mac->relief(dvec3(dirs[k]));
                    if (kind != "lake" && (r.x < 100.0f || air[k].air.z > 0.3f)) continue;
                    double relief = std::min(r.w / 1200.0, 1.5) + std::min(r.x / 2500.0, 1.0), rh = air[k].air.y, U = glm::length(weather::wind(b, dvec3(dirs[k]), world_->simTime, 1.0));
                    double s = kind == "fog"    ? relief + 1.5 * smoothstepd(0.5, 0.75, rh) - 3.5 * w[k].x - 0.5 * std::max(U - 3.0, 0.0) + (air[k].air.x > -5.0f ? 0.5 : 0.0)
                               : kind == "lake" ? (air[k].air.z > 0.2f && r.x > 5.0f ? air[k].past.z + air[k].air.z : -1e8)
                               : kind == "lee"  ? air[k].past.y / 1000.0 + relief * 0.3 + std::min(U / 15.0, 1.0)
                                                : air[k].past.x / 1000.0 + relief * 0.5 + 1.5 * smoothstepd(0.5, 0.8, rh) + std::min(U / 15.0, 1.0);
                    if (s > best) best = s, at = k;
                }
                // The highest ground around there.
                dvec3 c(dirs[at]), top = c, e1 = glm::normalize(glm::cross(dvec3(0, 0, 1), c)), e2 = glm::cross(c, e1);
                double hTop = -1e9;
                for (int y = -20; y <= 20; y++)
                    for (int x = -20; x <= 20; x++) {
                        dvec3 d = glm::normalize(c + (e1 * (double)x + e2 * (double)y) * (2000.0 / b.radius));
                        double wl, h = mac->height(d, &wl, 0.0f, 99, false);
                        if (kind == "fog" ? -h > hTop && wl < h : h > hTop) hTop = kind == "fog" ? -h : h, top = d;
                    }
                dvec3 wd = weather::wind(b, top, world_->simTime, 1.0), side = glm::normalize(wd - top * glm::dot(wd, top));
                if (kind == "fog") { // look towards the light
                    side = -glm::normalize(sunB - top * glm::dot(sunB, top));
                } else if (kind == "windward" || kind == "peak") side = -side;
                dvec3 pos = glm::normalize(top + side * (dist / b.radius)), look = glm::normalize(top - pos * glm::dot(top, pos));
                if (dist < 1.0) look = side;
                double ground = systemRenderer_->surfaceHeight(*world_, i, pos);
                LOGI("oroview %s: summit or valley at %.0f m, camera ground at %.0f m, cloud base %.0f m, air risen %.0f sunk %.0f m, humidity %.0f%%, cover %.2f, wind %.0f m/s", kind.c_str(),
                     std::abs(hTop), ground, mac->cloudBaseR(top, b.radius, b.atm.cloudHeight) - b.radius, air[at].past.x, air[at].past.y, air[at].air.y * 100.0, w[at].x, glm::length(wd));
                dvec3 up = q * pos;
                cam_.pos = world_->system->bodyPos(i) + up * (b.radius + ground + alt);
                double p = pitch * PI / 180.0;
                lookAt(q * look * std::cos(p) + up * std::sin(p), &up);
                attachToBody(i);
            }
        } else if (cmd == "findsnow") {
            // findsnow <body> <altitude m> <pitch> [tries]: let the weather move on, 4 hours at a time, until
            // it snows on frozen land in daylight, and stand there
            int i, tries = 60;
            double alt, pitch;
            ss >> i >> alt >> pitch >> tries;
            StarSystem& sys = *world_->system;
            const Body& b = sys.bodies[i];
            const PlanetMacro* mac = systemRenderer_->planets()->macro(b.id);
            dvec3 sun;
            sys.irradiance(b.pos, &sun);
            dvec3 sunB = glm::normalize(glm::inverse(b.orientation(world_->simTime)) * sun);
            std::vector<vec3> dirs;
            for (int y = 0; y < 90; y++)
                for (int x = 0; x < 180; x++) {
                    double la = (-88.0 + 176.0 * y / 89.0) * PI / 180.0, lo = 2.0 * PI * x / 180.0;
                    dvec3 d(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la));
                    if (glm::dot(d, sunB) > 0.12) dirs.push_back(vec3(d));
                }
            std::vector<vec4> w;
            double best = 0;
            dvec3 at(0, 0, 1);
            std::vector<PlanetRenderer::AirProbe> air;
            if (mac && systemRenderer_->planets()->probeWeather(b, dirs, w, nullptr, &air))
                for (size_t k = 0; k < w.size(); k++) {
                    vec4 m0, m1;
                    mac->sample(dvec3(dirs[k]), m0, m1);
                    // (Cold now, air and ground, whatever the yearly mean.)
                    const weather::Season* se = systemRenderer_->planets()->season(b.id);
                    if (m0.x < 30.0f || air[k].air.x > -2.0f || (se && m1.x + se->at(std::asin(dirs[k].z)).x > -2.0f)) continue;
                    double s = w[k].z + m1.z * 0.3; // hills make a better view
                    if (w[k].z > 0.4 && s > best) { best = s; at = dvec3(dirs[k]); }
                }
            if (best > 0) {
                double la = std::asin(at.z) * 180.0 / PI, lo = std::atan2(at.y, at.x) * 180.0 / PI;
                LOGI("findsnow: at lat %.1f lon %.1f after %.1f days", la, lo, world_->simTime / 86400.0);
                std::ostringstream o;
                o << "surface " << i << " " << alt << " " << la << " " << lo << " " << pitch;
                script_.push_front(o.str());
            } else if (tries > 0) {
                std::ostringstream o;
                o << "findsnow " << i << " " << alt << " " << pitch << " " << tries - 1;
                script_.push_front(o.str());
                script_.push_front("wait 14"); // for the new weather map
                script_.push_front("advance 14400");
            } else LOGW("findsnow: none");
        } else if (cmd == "findworld") {
            // findworld <titan|venus|desert|ice|lava|volcanic|icegiant|gasgiant|ocean> <k>: jump to the k-th nearest
            // system that has one (the body's index is logged)
            std::string kind;
            int k = 0, tries = 40;
            ss >> kind >> k >> tries;
            const int nth = k;
            foundWorld_ = -1;
            BodyType want = kind == "titan" ? BodyType::Titan : kind == "venus" ? BodyType::Venusian : kind == "desert" ? BodyType::Desert
                          : kind == "ice" ? BodyType::Ice : kind == "lava" ? BodyType::Lava : kind == "volcanic" ? BodyType::Volcanic
                          : kind == "icegiant" ? BodyType::IceGiant : kind == "ocean" ? BodyType::Ocean : BodyType::GasGiant;
            dvec3 camLy = world_->host->toLocalLy(cam_.pos);
            std::vector<std::pair<double, const StarDesc*>> list;
            for (auto& sec : world_->stars.sectors())
                for (auto& st : sec->stars)
                    if (st.lum > 0.05f && glm::length(st.posLy - camLy) < 60.0) list.push_back({glm::length(st.posLy - camLy), &st});
            std::sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.first < b.first; });
            for (auto& [d, st] : list) {
                auto sys = StarSystem::generate(*st, world_->host->fromLocalLy(st->posLy), world_->simTime, false);
                int at = -1;
                for (size_t j = 0; j < sys->bodies.size(); j++)
                    if (sys->bodies[j].type == want && (want != BodyType::Desert || sys->bodies[j].surf.meanTempC < 30.0f)) { at = (int)j; break; }
                if (at < 0 || k-- > 0) continue;
                StarDesc s = *st;
                cam_.pos = world_->host->fromLocalLy(s.posLy) + dvec3(2e11, 0, 0);
                world_->activateSystem(s);
                foundWorld_ = at;
                LOGI("findworld %s: body %d, %s, %.1f ly away, %.2g bar, %.0f K", kind.c_str(), at, world_->system->bodies[at].name.c_str(), d,
                     world_->system->bodies[at].atm.pressure, world_->system->bodies[at].temperature);
                break;
            }
            if (foundWorld_ < 0 && tries > 0) { // (the stars around take a moment to appear)
                script_.push_front("findworld " + kind + " " + std::to_string(nth) + " " + std::to_string(tries - 1));
                scriptWait_ = 10;
            } else if (foundWorld_ < 0) {
                LOGE("FAIL: findworld: no such world within 60 light years");
                script_.clear();
                script_.push_back("quit");
            }
        } else if (cmd == "cometview") {
            // cometview <body> <distance km> <angle from the star deg> <roll deg>: look at a comet from so far
            // away; 0: from the star's side, 90: from the side, 180: against the light
            int i;
            double km, ang, roll;
            ss >> i >> km >> ang >> roll;
            if (world_->system && i >= 0 && i < (int)world_->system->bodies.size()) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dvec3 sun(1, 0, 0);
                sys.irradiance(b.pos, &sun);
                // (Seen from above its orbit when the roll is 0.)
                dvec3 n = glm::cross(b.pos - sys.bodies[0].pos, b.vel - sys.bodies[0].vel);
                n = glm::normalize(n - sun * glm::dot(n, sun));
                dvec3 e = glm::cross(sun, n), side = n * std::cos(roll * PI / 180.0) + e * std::sin(roll * PI / 180.0);
                dvec3 from = sun * std::cos(ang * PI / 180.0) + side * std::sin(ang * PI / 180.0);
                cam_.pos = sys.bodyPos(i) + from * km * 1000.0;
                // The tail to the right.
                dvec3 up = glm::cross(-sun, from);
                if (glm::length(up) < 0.05) up = n;
                lookAt(-from, &up);
                attachToBody(i);
                LOGI("cometview %s: %.3f AU from the star, activity %.3f", b.name.c_str(), glm::length(b.pos - sys.bodies[0].pos) / AU, cometActivity(sys.irradiance(b.pos)) * b.active);
            }
        } else if (cmd == "skyview") {
            // skyview <body> <target body> <altitude m> [pitch deg]: stand where the target is up in the night sky, and look at it
            int i, j;
            double alt, above = 22.0;
            ss >> i >> j >> alt >> above;
            if (world_->system && std::max(i, j) < (int)world_->system->bodies.size()) {
                StarSystem& sys = *world_->system;
                const Body& b = sys.bodies[i];
                dvec3 T = glm::normalize(sys.bodies[j].pos - b.pos), sun(1, 0, 0);
                sys.irradiance(b.pos, &sun);
                dvec3 away = -(sun - T * glm::dot(sun, T));
                away = glm::normalize(away);
                double h = above * PI / 180.0;
                dvec3 up = T * std::sin(h) + away * std::cos(h);
                double ground = systemRenderer_->surfaceHeight(*world_, i, glm::inverse(b.orientation(world_->simTime)) * up);
                cam_.pos = sys.bodyPos(i) + up * (b.radius + ground + alt);
                lookAt(T, &up);
                attachToBody(i);
                LOGI("skyview: day %.0f, target %.0f deg up, sun %.0f deg, %.2f AU away, activity %.3f", world_->simTime / DAY, above, std::asin(glm::dot(up, sun)) * 180.0 / PI, glm::length(sys.bodies[j].pos - b.pos) / AU,
                     cometActivity(sys.irradiance(sys.bodies[j].pos)) * sys.bodies[j].active);
            }
        } else if (cmd == "findsmall") {
            // findsmall <moon|inner|belt|trojan|stray|distant|comet|longcomet> <k>: the k-th largest small body
            // of a kind in this system (then: found <command with @>)
            std::string kind;
            int k = 0;
            ss >> kind >> k;
            SmallKind want = kind == "moon" ? SmallKind::IrregularMoon : kind == "inner" ? SmallKind::InnerMoon : kind == "belt" ? SmallKind::Belt : kind == "trojan" ? SmallKind::Trojan
                             : kind == "stray" ? SmallKind::Stray : kind == "distant" ? SmallKind::Distant : kind == "longcomet" ? SmallKind::LongComet : SmallKind::Comet;
            std::vector<int> list;
            if (world_->system)
                for (size_t i = 0; i < world_->system->bodies.size(); i++)
                    if (const Body& b = world_->system->bodies[i]; b.alive && b.smallKind == want) list.push_back((int)i);
            std::stable_sort(list.begin(), list.end(), [&](int a, int b) { return world_->system->bodies[a].radius > world_->system->bodies[b].radius; });
            foundWorld_ = k < (int)list.size() ? list[k] : -1;
            if (foundWorld_ < 0) {
                LOGE("FAIL: findsmall: only %zu of that kind here", list.size());
                script_.clear();
                script_.push_back("quit");
            } else {
                const Body& b = world_->system->bodies[foundWorld_];
                LOGI("findsmall %s: body %d, %s, radius %.2f km, a %.3f AU, e %.3f, %s", kind.c_str(), foundWorld_, b.name.c_str(), b.radius / 1e3, b.sma / AU, b.ecc, b.stuff.c_str());
            }
        } else if (cmd == "found") {
            // found <command...>: the command with every @ replaced by the body findworld came upon
            std::string rest;
            std::getline(ss, rest);
            for (size_t p; (p = rest.find('@')) != std::string::npos;) rest.replace(p, 1, std::to_string(foundWorld_));
            const size_t from = rest.find_first_not_of(' ');
            if (from != std::string::npos) script_.push_front(rest.substr(from));
        } else if (cmd == "compactview") {
            // compactview <body> <distance in GM/c^2> <angle above the disk deg> <azimuth deg>
            int i;
            double d, el, az;
            ss >> i >> d >> el >> az;
            if (world_->system && i < (int)world_->system->bodies.size()) compactView(i, d, el, az);
        } else if (cmd == "passes") {
            // passes <frames> <label>: measure how long each pass takes, on average
            int n = 30;
            std::string label;
            ss >> n >> label;
            gpuProfileRun(n, label);
            scriptWait_ = n + 2;
            break;
        } else if (cmd == "shaders") {
            // shaders <dir>: go on with the shaders of another directory (to compare the same picture)
            std::string dir;
            ss >> dir;
            setShaderDir(dir);
            renderer_.reloadShaders();
            systemRenderer_->reload();
        } else if (cmd == "giantview") {
            // giantview <body> <oval|outbreak> <k> <distance in radii> [tries]: over the k-th of what lives in the
            // clouds of a giant, when it has come round to the day side
            int i = -1, k = 0, tries = 48;
            std::string kind;
            double dist = 1.5;
            ss >> i >> kind >> k >> dist >> tries;
            StarSystem* sys = world_->system.get();
            if (!sys || i < 0 || i >= (int)sys->bodies.size() || (sys->bodies[i].type != BodyType::GasGiant && sys->bodies[i].type != BodyType::IceGiant)) {
                LOGW("giantview: body %d is no giant", i);
                continue;
            }
            const Body& b = sys->bodies[i];
            const giants::Weather w = giants::weather(b, world_->simTime);
            std::vector<vec4> all; // latitude, longitude, size, strength
            if (kind == "oval") {
                for (auto& v : w.vortex)
                    if (v.strength > 0.0f) all.push_back(vec4((float)v.lat, (float)std::remainder(v.lon, 2.0 * PI), v.radius, v.strength));
            } else
                for (auto& p : w.plume)
                    if (p.strength > 0.0f) all.push_back(vec4((float)p.lat, (float)std::remainder(p.lon, 2.0 * PI), p.width, p.strength));
            if (k < 0 || k >= (int)all.size()) {
                LOGW("giantview: only %zu of them now", all.size());
                continue;
            }
            dvec3 dir(std::cos(all[k].x) * std::cos(all[k].y), std::cos(all[k].x) * std::sin(all[k].y), std::sin(all[k].x)), sun;
            sys->irradiance(b.pos, &sun);
            dquat q = b.orientation(world_->simTime);
            if (glm::dot(q * dir, sun) < 0.6 * std::cos(all[k].x) && tries > 0) {
                world_->simTime += std::abs(b.rotPeriod) / 48.0;
                std::ostringstream o;
                o << "giantview " << i << ' ' << kind << ' ' << k << ' ' << dist << ' ' << tries - 1;
                script_.push_front(o.str());
                scriptWait_ = 1;
                break;
            }
            LOGI("giantview: %s at lat %.1f lon %.1f, %.0f km across, strength %.2f", kind.c_str(), all[k].x * 180.0 / PI, all[k].y * 180.0 / PI, 2.0 * all[k].z * b.radius / 1000.0, all[k].w);
            dvec3 out = q * dir;
            cam_.pos = sys->bodyPos(i) + out * (b.radius * dist);
            lookAt(-out, &b.spinAxis); // (north is up)
            attachToBody(i);
        } else if (cmd == "giantstorm") {
            // giantstorm <body> <age> <distance m> <altitude m> <pitch> [turn]: before a thunderstorm of a giant that is so old
            // (0..1), by day (age below 0: at night); turn: from where, in degrees from the sun's side.
            // giantstorm again: the same one from the same side as it is now
            std::string first;
            ss >> first;
            StarSystem* sys = world_->system.get();
            GiantStorm& g = giantStorm_;
            const bool again = first == "again";
            if (!again) {
                g = GiantStorm();
                g.body = std::atoi(first.c_str());
                ss >> g.age >> g.dist >> g.alt >> g.pitch >> g.turn;
            }
            if (!sys || g.body < 0 || g.body >= (int)sys->bodies.size() || !isGiant(sys->bodies[g.body].type)) {
                LOGW("giantstorm: body %d is no giant", g.body);
                continue;
            }
            const Body& b = sys->bodies[g.body];
            dvec3 sun;
            sys->irradiance(b.pos, &sun);
            const dquat q = b.orientation(world_->simTime);
            const dvec3 sunB = glm::inverse(q) * sun;
            std::vector<giants::Cell> all;
            const giants::Cell* best = nullptr;
            if (again) {
                giants::cells(b, world_->simTime, g.dir, 9.0e6, all);
                for (const giants::Cell& c : all)
                    if (c.seed == g.seed) best = &c;
                if (!best) LOGW("giantstorm: it is gone");
            } else {
                const dvec3 side = glm::normalize(glm::cross(dvec3(0, 0, 1), sunB)); // (in the morning, to have some hours of light)
                giants::cells(b, world_->simTime, glm::normalize(g.age < 0.0 ? -sunB + side * 0.5 : sunB - side * 0.9 + dvec3(0, 0, 0.2)), 0.25 * b.radius, all);
                double score = -1e9;
                for (const giants::Cell& c : all) {
                    const double x = c.radius / 40000.0 / (giants::cloudUnit(b) / 27000.0) - 6.0 * std::abs(c.age - std::abs(g.age));
                    if (x > score) score = x, best = &c;
                }
                if (!best) LOGW("giantstorm: none there now");
            }
            if (!best) continue;
            g.seed = best->seed;
            g.dir = best->dir;
            const dvec3 up = best->dir;
            if (!again) {
                const dvec3 to = glm::normalize(sunB - up * glm::dot(sunB, up)), across = glm::cross(up, to);
                const double a = g.turn * PI / 180.0;
                g.from = to * std::cos(a) + across * std::sin(a);
            }
            const dvec3 from = glm::normalize(g.from - up * glm::dot(g.from, up)), at = glm::normalize(up + from * (g.dist / b.radius));
            const dvec3 way = -glm::normalize(from - at * glm::dot(from, at));
            const double p = g.pitch * PI / 180.0;
            cam_.pos = sys->bodyPos(g.body) + q * (at * (b.radius + g.alt));
            const dvec3 upW = q * at;
            lookAt(q * (way * std::cos(p) + at * std::sin(p)), &upW);
            attachToBody(g.body);
            LOGI("giantstorm: age %.2f, tower %.2f of %.0f km, anvil %.2f of %.0f km, sun %.0f deg high", best->age, best->tower, best->radius / 1000.0, best->anvil, best->anvilRadius / 1000.0,
                 std::asin(glm::dot(best->dir, sunB)) * 180.0 / PI);
        } else if (cmd == "pairview") {
            // pairview <body> <other body> <distance in radii of the first> [degrees aside] [tries]: past the first at the other,
            // when the sun stands behind the camera
            int i = -1, j = -1, tries = 200;
            double dist = 4.0, aside = 12.0;
            ss >> i >> j >> dist >> aside >> tries;
            StarSystem* sys = world_->system.get();
            if (!sys || std::min(i, j) < 0 || std::max(i, j) >= (int)sys->bodies.size() || i == j) continue;
            const Body& a = sys->bodies[i];
            dvec3 sun;
            sys->irradiance(a.pos, &sun);
            const dvec3 to = glm::normalize(sys->bodies[j].pos - a.pos);
            const double lit = -glm::dot(to, sun);
            if ((lit < 0.45 || lit > 0.93) && tries > 0) {
                double sma, e;
                dvec3 p, n;
                const Body& m = a.level > sys->bodies[j].level ? a : sys->bodies[j];
                const double P = sys->osculating(&m - sys->bodies.data(), sma, e, p, n) ? 2.0 * PI * std::sqrt(sma * sma * sma / (G * (sys->bodies[std::max(m.parent, 0)].mass + m.mass))) : 86400.0;
                world_->simTime += P / 48.0;
                script_.push_front("pairview " + std::to_string(i) + " " + std::to_string(j) + " " + std::to_string(dist) + " " + std::to_string(aside) + " " + std::to_string(tries - 1));
                scriptWait_ = 1;
                break;
            }
            const dvec3 up = sys->bodies[std::max(a.parent, 0)].type == BodyType::Star ? a.spinAxis : sys->bodies[a.parent].spinAxis, side = glm::normalize(glm::cross(to, up));
            const double w = aside * PI / 180.0;
            const dvec3 back = -(to * std::cos(w) + side * std::sin(w)), at = back * (a.radius * dist);
            cam_.pos = sys->bodyPos(i) + at;
            // (Looking between the two.)
            lookAt(glm::normalize(glm::normalize(-at) + glm::normalize(sys->bodies[j].pos - a.pos - at)), &up);
            attachToBody(i);
        } else if (cmd == "dustview") {
            // dustview <body> <distance in radii> [tries]: over the greatest dust storm of a desert world by day, when
            // there is one
            int i = -1, tries = 300;
            double dist = 2.0;
            ss >> i >> dist >> tries;
            StarSystem* sys = world_->system.get();
            if (!sys || i < 0 || i >= (int)sys->bodies.size() || sys->bodies[i].type != BodyType::Desert || !sys->bodies[i].atm.clouds) {
                LOGW("dustview: body %d is no desert with weather", i);
                continue;
            }
            const Body& b = sys->bodies[i];
            weather::DustStorm storms[weather::DUST_STORMS], best;
            weather::dustStorms(b, world_->simTime, storms);
            for (auto& d : storms)
                if (d.amount * std::min(d.radius, 0.5f) > best.amount * std::min(best.radius, 0.5f)) best = d;
            dvec3 sun, out = b.orientation(world_->simTime) * dvec3(best.center);
            sys->irradiance(b.pos, &sun);
            const bool up = best.amount > 0.5f && best.radius > 0.12f;
            if ((!up || glm::dot(out, sun) < 0.45) && tries > 0) {
                world_->simTime += up ? std::abs(b.rotPeriod) / 24.0 : 86400.0;
                script_.push_front("dustview " + std::to_string(i) + " " + std::to_string(dist) + " " + std::to_string(tries - 1));
                scriptWait_ = 1;
                break;
            }
            LOGI("dustview: a storm %.0f km across, amount %.2f", 2.0 * best.radius * b.radius / 1000.0, best.amount);
            cam_.pos = sys->bodyPos(i) + out * (b.radius * dist);
            lookAt(-out);
            attachToBody(i);
        } else if (cmd == "lowview") {
            // lowview <body> <k> <distance in radii> [tries]: over the k-th strongest low (from 5 on: tropical storms) by day
            int i = -1, k = 0, tries = 48;
            double dist = 1.5;
            ss >> i >> k >> dist >> tries;
            StarSystem* sys = world_->system.get();
            if (!sys || i < 0 || i >= (int)sys->bodies.size() || !sys->bodies[i].atm.clouds || !isRocky(sys->bodies[i].type)) {
                LOGW("lowview: body %d has no weather", i);
                continue;
            }
            const Body& b = sys->bodies[i];
            double ea, eb, wa, fa, fb;
            weather::epochs(world_->simTime, ea, eb, wa, fa, fb);
            weather::Cyclone all[weather::CYCLONES];
            weather::cyclones(b, wa > 0.5 ? ea : eb, world_->simTime, all);
            const int from = k >= 5 ? 5 : 0, to = k >= 5 ? weather::CYCLONES : 5;
            std::sort(all + from, all + to, [](const weather::Cyclone& p, const weather::Cyclone& q) { return p.vmax > q.vmax; });
            const weather::Cyclone& c = all[std::clamp(k, 0, weather::CYCLONES - 1)];
            const double turn = weather::zonalOmega(b, std::asin(c.center.z)) * (wa > 0.5 ? fa : fb) * weather::PERIOD;
            dvec3 dir(c.center.x * std::cos(turn) - c.center.y * std::sin(turn), c.center.x * std::sin(turn) + c.center.y * std::cos(turn), c.center.z), sun;
            sys->irradiance(b.pos, &sun);
            dvec3 out = b.orientation(world_->simTime) * dir;
            if (glm::dot(out, sun) < 0.55 && tries > 0) {
                world_->simTime += std::abs(b.rotPeriod) / 48.0;
                script_.push_front("lowview " + std::to_string(i) + " " + std::to_string(k) + " " + std::to_string(dist) + " " + std::to_string(tries - 1));
                scriptWait_ = 1;
                break;
            }
            LOGI("lowview: lat %.1f lon %.1f, winds of %.0f m/s, strength %.2f", std::asin(dir.z) * 180.0 / PI, std::atan2(dir.y, dir.x) * 180.0 / PI, c.vmax, c.strength);
            cam_.pos = sys->bodyPos(i) + out * (b.radius * dist);
            lookAt(-out, &b.spinAxis); // (north is up)
            attachToBody(i);
        } else if (cmd == "listen") {
            // listen <file> [seconds]: take further lines from a file as soon as it is there (it is removed), again
            // and again, until none has come for so long
            std::string file;
            double limit = 240.0;
            ss >> file >> limit;
            const double now = SDL_GetTicks() * 0.001;
            if (listenSince_ < 0.0) {
                listenSince_ = listenSaid_ = now;
                LOGI("listen: ready");
            } else if (now - listenSaid_ > 20.0) {
                listenSaid_ = now;
                LOGI("listen: still waiting");
            }
            script_.push_front(line);
            std::ifstream in(file);
            if (in) {
                std::vector<std::string> more;
                for (std::string l; std::getline(in, l);)
                    if (!l.empty()) more.push_back(l);
                in.close();
                std::remove(file.c_str());
                for (size_t k = more.size(); k-- > 0;) script_.push_front(more[k]);
                listenSince_ = -1.0;
            } else if (now - listenSince_ > limit) {
                LOGI("listen: nothing more came");
                script_.clear();
                script_.push_back("quit");
            } else {
                scriptWait_ = 2;
                break;
            }
        } else if (cmd == "env") {
            // env <NAME> [value]: set or clear one of the switches for testing that are read every frame
            std::string name, value;
            ss >> name;
            if (ss >> value) setenv(name.c_str(), value.c_str(), 1);
            else unsetenv(name.c_str());
        } else if (cmd == "fps") {
            LOGI("fps %.1f (%.1f ms)", fps_, frameMs_);
        } else if (cmd == "info") {
            if (world_->system) {
                StarSystem& sys = *world_->system;
                for (size_t i = 0; i < sys.bodies.size(); i++) {
                    const Body& b = sys.bodies[i];
                    double oa = 0, oe = -1;
                    dvec3 pp, nn;
                    if (i > 0 && b.alive && !sys.osculating((int)i, oa, oe, pp, nn)) oe = 9;
                    LOGI("  [%zu] %-22s %-18s r=%.0f km m=%.3g ME a0=%.3g AU now a=%.4g AU e=%.3f%s", i, b.name.c_str(), kindName(b),
                         b.radius / 1e3, b.mass / M_EARTH, b.sma / AU, oa / AU, oe, b.alive ? "" : " (merged)");
                }
            }
        } else LOGW("unknown script command: %s", cmd.c_str());
    }
}

int App::run() {
    if (!initWindow()) return 1;
    if (!renderer_.init()) LOGE("renderer init had shader errors");
    if (!galaxyRenderer_.init(renderer_)) LOGE("galaxy renderer init had shader errors");
    if (!starRenderer_.init()) LOGE("star renderer init had shader errors");
    systemRenderer_ = std::make_unique<SystemRenderer>();
    if (!systemRenderer_->init(renderer_)) LOGE("system renderer init had shader errors");

    if (!opt_.script.empty()) {
        std::ifstream f(opt_.script);
        std::string line;
        while (std::getline(f, line)) script_.push_back(line);
    }
    setSeed(opt_.seed);

    uint64_t last = SDL_GetTicksNS();
    double fpsAcc = 0;
    int fpsFrames = 0;
    while (running_) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) handleEvent(e);
        if (!hands_.empty()) {
            e = hands_.front();
            hands_.pop_front();
            if (e.type == SDL_EVENT_MOUSE_MOTION) cursorX_ = e.motion.x, cursorY_ = e.motion.y;
            handleEvent(e);
        }
        uint64_t now = SDL_GetTicksNS();
        if (frame_ > 2 && now - last > 300000000ull) LOGI("slow frame: %.0f ms", (now - last) * 1e-6);
        double dt = std::min((now - last) * 1e-9, 0.1);
        last = now;
        wallTime_ += dt;
        fpsAcc += dt;
        fpsFrames++;
        if (fpsAcc > 0.5) {
            fps_ = fpsFrames / fpsAcc;
            frameMs_ = fpsAcc / fpsFrames * 1000.0;
            fpsAcc = 0;
            fpsFrames = 0;
        }
        runScript();

        SDL_GetWindowSizeInPixels(window_, &width_, &height_);
        if (width_ <= 0 || height_ <= 0) {
            SDL_Delay(16);
            continue;
        }
        world_->update(cam_.pos, dt);
        // A selected star whose system is now active becomes the star body.
        if (sel_.kind == Selection::StarK && world_->system && world_->system->star.id == sel_.id && !travel_.active) {
            Selection s;
            s.kind = Selection::BodyK;
            s.id = world_->system->bodies[0].id;
            s.body = 0;
            sel_ = s;
        }
        updateCamera(dt);

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        if (cursorHeld_ > 0) {
            cursorHeld_--;
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(cursorX_, cursorY_);
        }
        ImGui::NewFrame();

        FrameView v = makeView();
        renderer_.starGain = starBrightness_;
        {
            // Incident metering only inside a system's sunlit neighbourhood.
            double E = world_->system ? world_->system->irradiance(cam_.pos - world_->system->origin) : 0.0;
            renderer_.incidentIrradiance = E > 0.05 ? E * W_TO_SCENE : 0.0;
            // From high above a world with clouds one looks down on much white: exposed for less, or its lights
            // and shades would all end up at the top of the scale, and the clouds look like paper.
            renderer_.whiteLevel = 1.2;
            if (const int at = world_->system && camFrameId_ ? world_->system->findById(camFrameId_) : -1; at >= 0) {
                const Body& b = world_->system->bodies[at];
                if (b.atm.clouds && isRocky(b.type))
                    renderer_.whiteLevel = glm::mix(1.2, 0.7, smoothstepd(6000.0, 45000.0, glm::length(cam_.pos - world_->system->bodyPos(at)) - b.radius));
            }
            // Eyes adapt to the colour of the light: mostly balance out the tint of
            // the star lighting the scene, so an orange dwarf's overcast is grey
            // rather than brown, but keep a hint of it.
            renderer_.whiteBalance = vec3(1.0f);
            // Next to an accretion disk the picture itself sets the exposure.
            bool atDisk = false;
            if (world_->system)
                for (size_t i = 0; i < world_->system->bodies.size(); i++) {
                    const Body& b = world_->system->bodies[i];
                    if (b.alive && isCompactBody(b) &&
                        glm::length(world_->system->bodyPos((int)i) - cam_.pos) < std::max(b.diskInner * 400.0, b.radius * 200.0))
                        atDisk = true;
                }
            if (atDisk) {
                renderer_.incidentIrradiance = 0.0;
                // The eye adapts part of the way to its hot blue light too.
                for (const Body& b : world_->system->bodies)
                    if (b.alive && isCompactBody(b) && b.diskOuter > 0) {
                        vec3 white = glm::mix(vec3(1.0f), blackbodyColor(b.temperature), 0.6f);
                        renderer_.whiteBalance = glm::dot(white, vec3(0.2126f, 0.7152f, 0.0722f)) / white;
                    }
            }
            if (E > 0.05 && !atDisk) {
                StarSystem& sys = *world_->system;
                double best = 0.0;
                vec3 c(1.0f);
                for (size_t i = 0; i < sys.bodies.size(); i++) {
                    const Body& b = sys.bodies[i];
                    if (!b.alive || b.type != BodyType::Star) continue;
                    double f = b.luminosity / std::max(glm::length2(sys.bodyPos((int)i) - cam_.pos), 1.0);
                    if (f > best) {
                        best = f;
                        c = blackbodyColor(b.temperature);
                    }
                }
                const vec3 lum(0.2126f, 0.7152f, 0.0722f);
                // ... and to the air: deep or dusty atmospheres redden all daylight.
                // Balanced for the light at noon, so sunsets stay warm.
                for (size_t i = 0; i < sys.bodies.size(); i++) {
                    const Body& b = sys.bodies[i];
                    if (!b.alive || !b.atm.present) continue;
                    const Atmosphere& a = b.atm;
                    double h = std::max(glm::length(sys.bodyPos((int)i) - cam_.pos) - b.radius, 0.0);
                    if (h > a.height) continue;
                    vec3 od = a.rayleigh * (float)(a.scaleHeightR * std::exp(-h / a.scaleHeightR)) +
                              (a.mie + a.mieAbsorb) * (float)(a.scaleHeightM * std::exp(-h / a.scaleHeightM));
                    vec3 t = glm::exp(-od);
                    t = glm::max(t / std::max(t.r, std::max(t.g, t.b)), vec3(0.15f));
                    c *= glm::mix(vec3(1.0f), t, 0.8f);
                }
                vec3 white = glm::mix(vec3(1.0f), c, 0.85f * (float)smoothstepd(0.05, 5.0, E));
                renderer_.whiteBalance = glm::dot(white, lum) / white;
            }
        }
        gpuProfile("cpu");
        renderer_.beginScene(v);
        galaxyRenderer_.render(renderer_, v, world_->universe, world_->host ? &*world_->host : nullptr);
        gpuProfile("sky");
        // Stars fade when the eye adapts to bright surroundings, but some stay visible.
        float adapt = (float)std::clamp(std::pow(renderer_.exposure() / 1e-3, 0.25), 0.03, 1.0);
        adapt = glm::mix(adapt, 1.0f, 0.4f * (float)renderer_.subjectWeight); // (less so for a small bright disc)
        // And they drown in a daylit sky.
        if (world_->system) {
            StarSystem& sys = *world_->system;
            for (size_t i = 0; i < sys.bodies.size(); i++) {
                const Body& b = sys.bodies[i];
                if (!b.alive || !b.atm.present) continue;
                dvec3 rel = cam_.pos - sys.bodyPos((int)i);
                double alt = glm::length(rel) - b.radius;
                if (alt > b.atm.height) continue;
                dvec3 sun;
                double E = sys.irradiance(b.pos, &sun) * W_TO_SCENE;
                double thick = std::clamp((b.atm.rayleigh.b * b.atm.scaleHeightR + b.atm.mie.g * b.atm.scaleHeightM) * 4.0, 0.0, 1.0);
                double sky = E * renderer_.exposure() * 0.1 * thick * std::exp(-std::max(alt, 0.0) / b.atm.scaleHeightR) *
                             smoothstepd(-0.14, 0.12, glm::dot(glm::normalize(rel), sun));
                adapt *= (float)std::exp(-40.0 * sky);
            }
        }
        starRenderer_.render(renderer_, v, world_->stars, starBrightness_ * adapt, world_->system ? 0.02 : 0.0);
        systemRenderer_->render(renderer_, v, *world_, sel_.kind == Selection::BodyK && world_->system ? world_->system->findById(sel_.id) : -1, galaxyRenderer_,
                                starBrightness_ * adapt);
        systemRenderer_->renderPost(renderer_, v, *world_);
        gpuProfile("rain etc");
        renderer_.endScene();
        gpuProfile("post");

        drawUi();
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (!pendingShot_.empty()) {
            saveScreenshot(pendingShot_);
            pendingShot_.clear();
        }
        if (flicker_.left > 0) watchFlicker();
        gpuProfile("ui");
        SDL_GL_SwapWindow(window_);
        gpuProfile("present");
        glCheck("frame");
        frame_++;
    }
    return 0;
}
