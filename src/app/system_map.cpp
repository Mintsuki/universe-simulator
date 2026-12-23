#include "app/system_map.h"
#include "core/jobs.h"
#include "system/small_bodies.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>

using namespace units;
static constexpr double DEG = 180.0 / PI;

static ImU32 colourOf(const Body& b, float alpha = 1.0f) {
    vec3 c;
    switch (b.type) {
    case BodyType::Star: c = blackbodyColor(b.temperature); c = glm::mix(c / std::max(c.r, std::max(c.g, c.b)), vec3(1.0f), 0.25f); break;
    case BodyType::GasGiant: case BodyType::IceGiant: c = (b.surf.bandColors[0] + b.surf.bandColors[1]) * 0.5f; break;
    case BodyType::Terrestrial: c = vec3(0.35f, 0.62f, 0.95f); break;
    case BodyType::Ocean: c = vec3(0.22f, 0.45f, 0.95f); break;
    case BodyType::Venusian: c = vec3(0.93f, 0.84f, 0.62f); break;
    case BodyType::Ice: c = vec3(0.80f, 0.90f, 0.97f); break;
    case BodyType::Lava: c = vec3(1.0f, 0.42f, 0.16f); break;
    case BodyType::Volcanic: c = vec3(0.92f, 0.80f, 0.35f); break;
    case BodyType::Titan: c = vec3(0.93f, 0.66f, 0.30f); break;
    case BodyType::Desert: c = vec3(0.85f, 0.56f, 0.33f); break;
    case BodyType::Comet: c = vec3(0.55f, 0.95f, 0.85f); break;
    case BodyType::Asteroid: c = b.smallKind == SmallKind::Distant ? vec3(0.66f, 0.64f, 0.75f) : vec3(0.74f, 0.66f, 0.56f); break;
    default: c = vec3(0.66f, 0.65f, 0.63f); break;
    }
    c = glm::clamp(c, vec3(0.0f), vec3(1.0f));
    if (std::max(c.r, std::max(c.g, c.b)) < 0.55f) c *= 0.55f / std::max(std::max(c.r, std::max(c.g, c.b)), 0.05f);
    return IM_COL32((int)(c.r * 255), (int)(c.g * 255), (int)(c.b * 255), (int)(alpha * 255));
}

dvec3 SystemMap::squeeze(const dvec3& p) const {
    double r = glm::length(p);
    if (!even || r <= 0) return p;
    return p * (unit_ * std::log1p(r / unit_) / r);
}

void SystemMap::focus(uint64_t id, double span) {
    focus_ = id;
    pan_ = vec2(0.0f);
    wantWhole_ = false;
    if (span > 0) spanTo_ = span;
}

void SystemMap::enter(const StarSystem& s, double t) {
    of_ = &s;
    star_ = s.star.id;
    focus_ = 0;
    wantWhole_ = true;
    // The plane most of what circles there keeps to.
    dvec3 L(0.0);
    double inner = 1e300;
    for (const Body& b : s.bodies) {
        if (!b.alive || b.small || b.type == BodyType::Star || b.level != 1) continue;
        dvec3 l = glm::cross(b.pos - s.bodies[0].pos, b.vel - s.bodies[0].vel);
        if (glm::length(l) > 0) L += glm::normalize(l);
        inner = std::min(inner, b.sma);
    }
    if (glm::length(L) < 1e-6) L = s.belts.empty() ? dvec3(0, 0, 1) : s.belts[0].frame * dvec3(0, 0, 1);
    north_ = glm::normalize(L);
    east_ = glm::normalize(glm::cross(std::abs(north_.x) < 0.9 ? dvec3(1, 0, 0) : dvec3(0, 1, 0), north_));
    unit_ = inner < 1e299 ? std::max(inner * 0.8, 0.02 * AU) : 0.3 * AU;
    dots_.clear();
    for (const Belt& b : s.belts) dots_.push_back(beltDots(b, t));
    dotsAt_ = t;
    dotPosAt_ = -1e300;
}

SystemMap::Result SystemMap::draw(const Context& c) {
    Result out;
    if (!visible) return out;
    const StarSystem& S = *c.sys;
    if (of_ != &S || star_ != S.star.id || dots_.size() != S.belts.size()) enter(S, c.simTime);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x * 0.96f, vp->Size.y * 0.94f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(640, 380), ImVec2(1e5f, 1e5f));
    ImGui::SetNextWindowBgAlpha(1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.035f, 0.04f, 0.055f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.20f, 0.22f, 0.27f, 1.0f));
    struct Pop { ~Pop() { ImGui::PopStyleColor(2); } } pop;
    if (!ImGui::Begin(("System of " + S.star.name() + "###systemmap").c_str(), &visible, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return out;
    }
    // ---- What to show
    if (ImGui::Checkbox("Even spacing", &even)) wantWhole_ = true, dotPosAt_ = -1e300;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Squeezes the distances, so that near and far orbits can be told apart.\nUnticked: true to scale");
    ImGui::SameLine();
    ImGui::Checkbox("Moons", &moons_);
    ImGui::SameLine();
    ImGui::Checkbox("Asteroids", &asteroids_);
    ImGui::SameLine();
    ImGui::Checkbox("Comets", &comets_);
    if (!S.belts.empty()) {
        ImGui::SameLine();
        ImGui::Checkbox("Belts", &belts_);
    }
    ImGui::SameLine();
    ImGui::Checkbox("Names", &names_);
    ImGui::SameLine();
    if (ImGui::Button("Whole system")) wantWhole_ = true, focus_ = 0;
    ImGui::SameLine();
    if (ImGui::Button("From above")) pitch_ = 90;
    ImGui::SameLine(0, 24);
    ImGui::TextUnformatted(c.clock.c_str());
    ImGui::SameLine();
    c.time();

    const float side = 330.0f;
    ImVec2 at = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    ImVec2 size(std::max(avail.x - side - 10.0f, 220.0f), std::max(avail.y - 22.0f, 160.0f)), end(at.x + size.x, at.y + size.y), mid(at.x + size.x * 0.5f, at.y + size.y * 0.5f);
    ImGui::InvisibleButton("##sky", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool over = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImGuiIO& io = ImGui::GetIO();

    // ---- Places on the map
    const dvec3 star = S.bodies[0].pos;
    const size_t N = S.bodies.size();
    std::vector<dvec3> place(N), off(N); // on the map; and what to add to a place round its parent
    std::vector<double> stretch(N, 1.0);
    for (size_t i = 0; i < N; i++) {
        const Body& b = S.bodies[i];
        // Moons keep the shape of their orbits, at the scale of the map where their planet is.
        const bool moon = b.level == 2 && b.parent >= 0 && S.bodies[b.parent].type != BodyType::Star;
        if (!moon) {
            dvec3 p = b.pos - star;
            place[i] = squeeze(p);
            double r = glm::length(p);
            stretch[i] = r > 0 ? glm::length(place[i]) / r : 1.0;
        }
    }
    for (size_t i = 0; i < N; i++) {
        const Body& b = S.bodies[i];
        if (b.level == 2 && b.parent >= 0 && S.bodies[b.parent].type != BodyType::Star) {
            stretch[i] = stretch[b.parent];
            place[i] = place[b.parent] + (b.pos - S.bodies[b.parent].pos) * stretch[i];
        }
    }
    int fi = focus_ ? S.findById(focus_) : 0;
    if (fi < 0) fi = 0, focus_ = 0;
    if (wantWhole_) {
        // Out to the last planet or belt, and the comets inside of that.
        double reach = 0;
        for (size_t i = 0; i < N; i++)
            if (const Body& b = S.bodies[i]; b.alive && b.level == 1 && !b.small && b.type != BodyType::Star) reach = std::max(reach, glm::length(squeeze(dvec3(b.sma * (1.0 + b.ecc), 0, 0))));
        for (const Belt& b : S.belts) reach = std::max(reach, squeeze(dvec3(b.aOut * 1.05, 0, 0)).x);
        if (reach <= 0)
            for (size_t i = 1; i < N; i++) reach = std::max(reach, std::min(glm::length(squeeze(dvec3(S.bodies[i].sma, 0, 0))), 30.0 * unit_));
        spanTo_ = std::max(reach, unit_ * 0.5) * 2.25;
        if (span_ <= 0) span_ = spanTo_;
        pan_ = vec2(0.0f);
        wantWhole_ = false;
    }
    // Turn, shift, zoom.
    if (held && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
        yaw_ -= io.MouseDelta.x * 0.3;
        pitch_ = std::clamp(pitch_ + io.MouseDelta.y * 0.3, -90.0, 90.0);
        dragged_ = true;
    }
    if (held && (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 1.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 1.0f))) pan_ += vec2(io.MouseDelta.x, io.MouseDelta.y);
    if (over && io.MouseWheel != 0.0f) {
        double f = std::pow(0.8, (double)io.MouseWheel), was = spanTo_;
        spanTo_ = std::clamp(spanTo_ * f, S.bodies[fi].radius * stretch[fi] * 3.0, 400.0 * AU * 200.0);
        f = spanTo_ / was;
        // (What lies under the cursor stays there, but for the body in the middle, which does.)
        if (glm::length(pan_) > 0.5f || focus_ == 0) {
            vec2 m(io.MousePos.x - mid.x, io.MousePos.y - mid.y);
            pan_ = m + (pan_ - m) * (float)(1.0 / f);
        }
    }
    const double ease = 1.0 - std::exp(-io.DeltaTime * 9.0);
    double before = span_;
    span_ = std::exp(lerpd(std::log(span_), std::log(spanTo_), ease));
    (void)before;
    middle_ += (place[fi] - middle_) * ease;
    if (glm::length(place[fi] - middle_) < span_ * 1e-3) middle_ = place[fi]; // (keep up with it at any speed of time)
    const double perPx = span_ / size.y;
    const double cy = std::cos(yaw_ / DEG), sy = std::sin(yaw_ / DEG), cp = std::cos(pitch_ / DEG), sp = std::sin(pitch_ / DEG);
    const dvec3 other = glm::cross(north_, east_), right = east_ * cy + other * sy, ahead = other * cy - east_ * sy, up = ahead * sp + north_ * cp;
    auto px = [&](const dvec3& p) {
        dvec3 d = p - middle_;
        return ImVec2(mid.x + pan_.x + (float)std::clamp(glm::dot(d, right) / perPx, -4e5, 4e5), mid.y + pan_.y - (float)std::clamp(glm::dot(d, up) / perPx, -4e5, 4e5));
    };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(at, end, true);
    dl->AddRectFilled(at, end, IM_COL32(7, 9, 14, 255));

    // ---- Rings of distance, in the plane
    {
        double half = span_ * 0.75;
        for (double au : {0.01, 0.03, 0.1, 0.3, 1.0, 3.0, 10.0, 30.0, 100.0, 300.0, 1000.0}) {
            double r = glm::length(squeeze(dvec3(au * AU, 0, 0)));
            if (r > half * 2.2 || r < perPx * 26.0) continue;
            std::vector<ImVec2> ring;
            for (int k = 0; k < 160; k++) ring.push_back(px((east_ * std::cos(k * TAU / 160) + other * std::sin(k * TAU / 160)) * r));
            dl->AddPolyline(ring.data(), 160, IM_COL32(60, 74, 100, 70), ImDrawFlags_Closed, 1.0f);
            char t[24];
            snprintf(t, sizeof t, "%g AU", au);
            ImVec2 p = px(-up * r);
            // (On the side towards the viewer.)
            dvec3 near = glm::length(ahead) > 0 ? -ahead * r : dvec3(0.0);
            p = px(near);
            dl->AddText(ImVec2(p.x + 4, p.y + 2), IM_COL32(90, 106, 136, 150), t);
        }
    }
    // ---- Belts
    if (belts_ && !dots_.empty()) {
        if (std::abs(c.simTime - dotsAt_) > 3e8) {
            for (size_t k = 0; k < S.belts.size(); k++) dots_[k] = beltDots(S.belts[k], c.simTime);
            dotsAt_ = c.simTime;
        }
        if (std::abs(c.simTime - dotPosAt_) > 600.0 || dotPosEven_ != even) {
            dotPosAt_ = c.simTime;
            dotPosEven_ = even;
            dotPos_.resize(dots_.size());
            for (size_t k = 0; k < dots_.size(); k++) {
                dotPos_[k].resize(dots_[k].size());
                const dmat3 f = glm::mat3_cast(S.belts[k].frame);
                JobSystem::get().parallelFor((int)(dots_[k].size() + 255) / 256, [&](int j) {
                    for (size_t i = (size_t)j * 256; i < std::min((size_t)j * 256 + 256, dots_[k].size()); i++) dotPos_[k][i] = vec3(squeeze(f * dots_[k][i].at(c.simTime - dotsAt_)) / AU);
                });
            }
        }
        const vec3 r3 = vec3(right * (AU / perPx)), u3 = vec3(up * (AU / perPx)), m3 = vec3(middle_ / AU);
        for (size_t k = 0; k < dotPos_.size(); k++) {
            const vec3 col = S.belts[k].color;
            for (size_t i = 0; i < dotPos_[k].size(); i++) {
                vec3 d = dotPos_[k][i] - m3;
                float x = mid.x + pan_.x + glm::dot(d, r3), y = mid.y + pan_.y - glm::dot(d, u3);
                if (x < at.x || y < at.y || x > end.x || y > end.y) continue;
                float b = (float)dots_[k][i].bright;
                dl->AddRectFilled(ImVec2(x, y), ImVec2(x + 1.3f, y + 1.3f), IM_COL32((int)(col.r * 255), (int)(col.g * 255), (int)(col.b * 255), (int)(150 * b)));
            }
        }
    }

    // ---- Orbits
    auto isMoon = [&](const Body& b) { return b.level == 2 && b.parent >= 0 && S.bodies[b.parent].type != BodyType::Star; };
    auto shown = [&](size_t i) {
        const Body& b = S.bodies[i];
        if (!b.alive) return false;
        if (b.id == c.selected || b.id == focus_) return true;
        if (isMoon(b)) return moons_ && b.sma * stretch[i] / perPx > (b.small ? 26.0 : 9.0);
        if (b.type == BodyType::Comet) return comets_;
        if (b.small) return asteroids_;
        return true;
    };
    int hot = -1; // under the cursor
    double hotD = 1e9;
    std::vector<ImVec2> spot(N);
    std::vector<float> disc(N, 0.0f);
    for (size_t i = 0; i < N; i++) {
        const Body& b = S.bodies[i];
        if (!shown(i)) continue;
        spot[i] = px(place[i]);
        double real = b.radius * stretch[i] / perPx;
        float icon = b.type == BodyType::Star ? 8.0f : b.type == BodyType::GasGiant ? 6.0f : b.type == BodyType::IceGiant ? 5.4f : b.type == BodyType::Comet ? 2.6f : b.small ? 1.9f : b.level == 2 ? 2.8f : 4.0f;
        disc[i] = (float)std::clamp(std::max(real, (double)icon), 0.0, 3000.0);
        if (over && !held) {
            double d = std::hypot(io.MousePos.x - spot[i].x, io.MousePos.y - spot[i].y) - disc[i];
            if (d < (b.small ? 6.0 : 10.0) && d + (b.small ? 5.0 : b.level == 2 ? 2.0 : 0.0) < hotD) hotD = d + (b.small ? 5.0 : b.level == 2 ? 2.0 : 0.0), hot = (int)i;
        }
    }
    for (size_t i = 0; i < N; i++) {
        const Body& b = S.bodies[i];
        if (!shown(i) || (b.type == BodyType::Star && i == 0)) continue;
        double a, e;
        dvec3 peri, nrm;
        const bool picked = b.id == c.selected || (int)i == hot;
        float strong = picked ? 1.0f : b.type == BodyType::Comet ? 0.42f : b.small ? (isMoon(b) ? 0.30f : 0.16f) : isMoon(b) ? 0.55f : 0.75f;
        const ImU32 base = picked ? IM_COL32(255, 214, 90, 255) : b.type == BodyType::Comet ? IM_COL32(110, 220, 200, 255) : b.small ? IM_COL32(190, 165, 135, 255) : isMoon(b) ? IM_COL32(170, 176, 190, 255) : IM_COL32(110, 160, 235, 255);
        auto tone = [&](float k) { return (base & 0x00FFFFFFu) | ((ImU32)(255.0f * std::clamp(strong * k, 0.0f, 1.0f)) << 24); };
        dvec3 centre = b.parent >= 0 ? S.bodies[b.parent].pos : star;
        if (b.parent < 0 && N > 1) centre = (S.bodies[0].pos * S.bodies[0].mass + S.bodies[1].pos * S.bodies[1].mass) / (S.bodies[0].mass + S.bodies[1].mass);
        auto put = [&](const dvec3& rel) { return isMoon(b) ? place[b.parent] + rel * stretch[i] : squeeze(centre + rel - star); };
        if (S.osculating((int)i, a, e, peri, nrm) && e < 1.0) {
            dvec3 q = glm::cross(nrm, peri), rel = b.pos - centre;
            double E0 = std::atan2(glm::dot(rel, q) / std::sqrt(1.0 - e * e), glm::dot(rel, peri) + a * e);
            const int SEG = a * stretch[i] / perPx < 40.0 ? 72 : 260;
            // Points crowd towards the body, and the line is brightest where it has just been.
            ImVec2 last = px(put(peri * (a * (std::cos(E0) - e)) + q * (a * std::sqrt(1.0 - e * e) * std::sin(E0))));
            for (int k = 1; k <= SEG; k++) {
                double u = (double)k / SEG, back = TAU * (u < 0.5 ? u * (0.05 + 0.95 * std::pow(2.0 * u, 1.5)) : 1.0 - (1.0 - u) * (0.05 + 0.95 * std::pow(2.0 * (1.0 - u), 1.5)));
                double E = E0 - back;
                ImVec2 p = px(put(peri * (a * (std::cos(E) - e)) + q * (a * std::sqrt(1.0 - e * e) * std::sin(E))));
                bool inside = std::max(p.x, last.x) > at.x && std::min(p.x, last.x) < end.x && std::max(p.y, last.y) > at.y && std::min(p.y, last.y) < end.y;
                if (inside) dl->AddLine(last, p, tone(0.35f + 0.65f * (float)std::pow(1.0 - u, 1.6)), picked ? 1.8f : b.small ? 1.0f : 1.3f);
                last = p;
            }
        } else {
            // Not bound: where it comes from and where it goes.
            double M = b.parent >= 0 ? S.bodies[b.parent].mass : S.bodies[0].mass, r0 = glm::length(b.pos - centre), step = 0.05 * std::sqrt(r0 * r0 * r0 / (G * M));
            dvec3 v0 = b.vel - (b.parent >= 0 ? S.bodies[b.parent].vel : S.bodies[0].vel);
            for (int way = -1; way <= 1; way += 2) {
                dvec3 r = b.pos - centre, v = v0;
                ImVec2 last = px(put(r));
                for (int k = 0; k < 120; k++) {
                    keplerDrift(G * M, r, v, way * step * (1.0 + k * 0.4));
                    ImVec2 p = px(put(r));
                    dl->AddLine(last, p, tone(way < 0 ? 0.9f : 0.4f), 1.2f);
                    last = p;
                }
            }
        }
    }
    // ---- The bodies, small ones first
    for (int pass = 0; pass < 2; pass++)
        for (size_t i = 0; i < N; i++) {
            const Body& b = S.bodies[i];
            if (!shown(i) || (b.small ? 0 : 1) != pass) continue;
            ImVec2 p = spot[i];
            float r = disc[i];
            if (p.x < at.x - r - 200 || p.y < at.y - r - 200 || p.x > end.x + r + 200 || p.y > end.y + r + 200) continue;
            if (b.type == BodyType::Star) {
                for (int k = 5; k >= 1; k--) dl->AddCircleFilled(p, r + k * k * 1.3f, colourOf(b, 0.055f));
                dl->AddCircleFilled(p, r, colourOf(b));
                continue;
            }
            dvec3 away = place[i] - place[0];
            ImVec2 q = px(place[i] + (glm::length(away) > 0 ? glm::normalize(away) : dvec3(0.0)) * perPx * 1000.0);
            vec2 out2(q.x - p.x, q.y - p.y); // away from the star, on the screen
            if (b.type == BodyType::Comet) {
                double act = cometActivity(S.irradiance(b.pos)) * b.active;
                float len = (float)(9.0 + 26.0 * smoothstepd(-7.0, 2.0, std::log(std::max(act, 1e-9))));
                vec2 d = out2 / 1000.0f * len;
                if (act > 1e-3)
                    for (int k = 0; k < 8; k++) dl->AddLine(ImVec2(p.x + d.x * k / 8, p.y + d.y * k / 8), ImVec2(p.x + d.x * (k + 1) / 8, p.y + d.y * (k + 1) / 8), IM_COL32(130, 190, 255, 210 - k * 25), 2.6f - k * 0.2f);
            }
            dl->AddCircleFilled(p, r, colourOf(b));
            if (r > 3.5f) {
                // Its night side.
                float l = glm::length(out2);
                if (l > 1.0f) {
                    out2 /= l;
                    float ang = std::atan2(out2.y, out2.x);
                    dl->PathArcTo(p, r + 0.3f, ang - (float)PI / 2, ang + (float)PI / 2, 0);
                    dl->PathFillConvex(IM_COL32(4, 6, 12, 150));
                }
            }
            if (b.rings) {
                std::vector<ImVec2> ring;
                dvec3 u = b.axisFrame * dvec3(1, 0, 0), v = b.axisFrame * dvec3(0, 1, 0);
                double R = r * perPx * 0.5 * (b.ringInner + b.ringOuter) / b.radius;
                for (int k = 0; k < 48; k++) ring.push_back(px(place[i] + (u * std::cos(k * TAU / 48) + v * std::sin(k * TAU / 48)) * R));
                dl->AddPolyline(ring.data(), 48, IM_COL32((int)(b.ringColor.r * 255), (int)(b.ringColor.g * 255), (int)(b.ringColor.b * 255), 190), ImDrawFlags_Closed, std::max(1.4f, r * 0.22f));
            }
            if (b.id == c.selected || (int)i == hot) dl->AddCircle(p, r + 5.0f, IM_COL32(255, 214, 90, 230), 0, 1.5f);
        }
    // Us.
    {
        dvec3 cam = c.camera - star, p3 = squeeze(cam);
        int dom = S.dominantBody(c.camera);
        if (dom > 0 && glm::length(c.camera - S.bodies[dom].pos) < S.bodies[dom].radius * 400.0) p3 = place[dom] + (c.camera - S.bodies[dom].pos) * stretch[dom];
        ImVec2 p = px(p3);
        if (glm::length(cam) < 2000.0 * AU) {
            dl->AddTriangleFilled(ImVec2(p.x, p.y - 7), ImVec2(p.x - 5, p.y - 16), ImVec2(p.x + 5, p.y - 16), IM_COL32(255, 80, 50, 235));
            if (names_) dl->AddText(ImVec2(p.x - ImGui::CalcTextSize("You").x * 0.5f, p.y - 31), IM_COL32(255, 120, 95, 220), "You");
        }
    }
    // ---- Names, the weightiest first, as long as there is room
    {
        std::vector<ImVec4> taken;
        std::vector<std::pair<double, int>> order;
        for (size_t i = 0; i < N; i++)
            if (shown(i)) {
                const Body& b = S.bodies[i];
                double w = (int)i == hot ? 100 : b.id == c.selected ? 90 : b.type == BodyType::Star ? 80 : b.level == 1 && !b.small ? 60 + std::log10(b.mass) * 0.1 : b.type == BodyType::Comet ? 40 + 10 * std::min(cometActivity(S.irradiance(b.pos)), 1.0) : b.small ? 10 + std::log10(b.radius) : 30 + std::log10(b.mass) * 0.1;
                order.push_back({-w, (int)i});
            }
        std::sort(order.begin(), order.end());
        int small = 0;
        for (auto& [w, i] : order) {
            const Body& b = S.bodies[i];
            const bool must = i == hot || b.id == c.selected;
            if (!names_ && !must) continue;
            // (Every pebble named would hide the rest: some, and more of them the closer one looks.)
            if (b.small && !must && b.type != BodyType::Comet && !isMoon(b) && ++small > (even ? 7 : 5) + (int)(8.0 * std::max(0.0, std::log2(glm::length(place[i]) * 2.0 / span_)))) continue;
            ImVec2 s = ImGui::CalcTextSize(b.name.c_str()), p(spot[i].x + disc[i] + 5, spot[i].y - s.y * 0.5f);
            ImVec4 q(p.x - 2, p.y - 1, p.x + s.x + 2, p.y + s.y + 1);
            if (q.z < at.x || q.x > end.x || q.w < at.y || q.y > end.y) continue;
            bool free = true;
            for (const ImVec4& o : taken) free &= !(q.x < o.z && q.z > o.x && q.y < o.w && q.w > o.y);
            if (!free && !must) continue;
            taken.push_back(q);
            dl->AddText(ImVec2(p.x + 1, p.y + 1), IM_COL32(0, 0, 0, 200), b.name.c_str());
            dl->AddText(p, must ? IM_COL32(255, 220, 110, 255) : b.type == BodyType::Comet ? IM_COL32(150, 235, 215, 220) : b.small ? IM_COL32(190, 176, 155, 170) : b.level == 2 ? IM_COL32(190, 195, 205, 200) : IM_COL32(185, 215, 255, 240), b.name.c_str());
        }
    }
    dl->PopClipRect();
    dl->AddRect(at, end, IM_COL32(60, 70, 90, 160));

    // ---- Picking
    if (hot >= 0) {
        const Body& b = S.bodies[hot];
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(b.name.c_str());
        ImGui::TextDisabled("%s", b.type == BodyType::Star ? starKindName(b.star.kind) : b.small ? bodyTypeDescription(b) : bodyTypeName(b.type));
        if (hot > 0) {
            ImGui::Text("%s from the star", c.distance(glm::length(b.pos - star)).c_str());
            if (isMoon(b)) ImGui::Text("%s from %s", c.distance(glm::length(b.pos - S.bodies[b.parent].pos)).c_str(), S.bodies[b.parent].name.c_str());
        }
        ImGui::Text("%s away from you", c.distance(glm::length(b.pos - c.camera)).c_str());
        ImGui::TextDisabled("Click: put it in the middle   Double click: go there");
        ImGui::EndTooltip();
    }
    // (hot is not looked for while a button is down: what the click began on counts.)
    if (hot >= 0) hovered_ = S.bodies[hot].id;
    else if (!held) hovered_ = 0;
    if (over && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && clicked_) {
        out.select = clicked_;
        out.visit = true;
        clicked_ = 0;
    } else if (over && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !dragged_ && hovered_) {
        out.select = clicked_ = hovered_;
        clickedAt_ = ImGui::GetTime();
    }
    // The map only moves once it is sure that no second click follows, or that would miss.
    if (clicked_ && ImGui::GetTime() - clickedAt_ > io.MouseDoubleClickTime) {
        focus_ = clicked_;
        pan_ = vec2(0.0f);
        clicked_ = 0;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragged_ = false;

    // ---- Beside it: the list of all there is
    ImGui::SetCursorScreenPos(ImVec2(end.x + 10, at.y));
    ImGui::BeginChild("##bodies", ImVec2(0, size.y));
    c.list();
    ImGui::EndChild();
    ImGui::SetCursorScreenPos(ImVec2(at.x, end.y + 4));
    ImGui::TextDisabled("Drag: turn   Right drag: shift   Wheel: zoom   Click: put in the middle   Double click or G: go there   V or Esc: close");
    ImGui::End();
    return out;
}
