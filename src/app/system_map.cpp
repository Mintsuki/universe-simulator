#include "app/system_map.h"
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

void SystemMap::focus(uint64_t id, double span) {
    wanted_ = id;
    wantSpan_ = span;
}

void SystemMap::zoom(double factor) {
    spanTo_ /= factor;
    zoomAt_ = dvec2(0.0);
}

void SystemMap::enter(const StarSystem& s) {
    of_ = &s;
    star_ = s.star.id;
    focus_ = 0;
    span_ = 0;
    lag_ = dvec3(0.0);
    wantWhole_ = true;
    // The plane most of what circles there keeps to.
    dvec3 L(0.0);
    for (int pass = 0; pass < 2 && glm::length(L) < 1e-6; pass++)
        for (const Body& b : s.bodies) {
            if (!b.alive || b.small != (pass == 1) || b.type == BodyType::Star || b.type == BodyType::Comet || b.level != 1) continue;
            dvec3 l = glm::cross(b.pos - s.bodies[0].pos, b.vel - s.bodies[0].vel);
            if (glm::length(l) > 0) L += glm::normalize(l);
        }
    north_ = glm::length(L) > 1e-6 ? glm::normalize(L) : dvec3(0, 0, 1);
    east_ = glm::normalize(glm::cross(std::abs(north_.x) < 0.9 ? dvec3(1, 0, 0) : dvec3(0, 1, 0), north_));
}

SystemMap::Result SystemMap::draw(const Context& c) {
    Result out;
    if (!visible) return out;
    const StarSystem& S = *c.sys;
    if (of_ != &S || star_ != S.star.id) enter(S);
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
    ImGui::Checkbox("Moons", &moons_);
    ImGui::SameLine();
    ImGui::Checkbox("Asteroids", &asteroids_);
    ImGui::SameLine();
    ImGui::Checkbox("Comets", &comets_);
    ImGui::SameLine();
    ImGui::Checkbox("Names", &names_);
    ImGui::SameLine();
    if (ImGui::Button("Whole system")) wantWhole_ = true;
    ImGui::SameLine();
    if (ImGui::Button("From above")) pitch_ = 90;
    ImGui::SameLine(0, 24);
    ImGui::TextUnformatted(c.clock.c_str());
    ImGui::SameLine();
    c.time();

    const float side = 330.0f;
    ImVec2 at = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    ImVec2 size(std::max(avail.x - side - 10.0f, 220.0f), std::max(avail.y - 22.0f, 160.0f)), end(at.x + size.x, at.y + size.y);
    const dvec2 mid(at.x + size.x * 0.5, at.y + size.y * 0.5);
    ImGui::InvisibleButton("##sky", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool over = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), let = ImGui::IsItemDeactivated();
    ImGuiIO& io = ImGui::GetIO();
    const dvec2 mouse(io.MousePos.x, io.MousePos.y);

    // ---- Where everything is (round the star, m)
    const dvec3 star = S.bodies[0].pos;
    const size_t N = S.bodies.size();
    std::vector<dvec3> place(N);
    for (size_t i = 0; i < N; i++) place[i] = S.bodies[i].pos - star;
    auto isMoon = [&](const Body& b) { return b.level == 2 && b.parent >= 0 && S.bodies[b.parent].type != BodyType::Star; };
    int fi = focus_ ? S.findById(focus_) : 0;
    if (fi < 0) fi = 0, focus_ = 0;

    // ---- The view
    double perPx = std::max(span_, 1.0) / size.y;
    dvec3 other = glm::cross(north_, east_), right, up, ahead;
    auto turn = [&] {
        const double cy = std::cos(yaw_ / DEG), sy = std::sin(yaw_ / DEG), cp = std::cos(pitch_ / DEG), sp = std::sin(pitch_ / DEG);
        right = east_ * cy + other * sy, ahead = other * cy - east_ * sy, up = ahead * sp + north_ * cp;
    };
    turn();
    auto flat = [&](const dvec3& d) { return dvec2(glm::dot(d, right), -glm::dot(d, up)) / perPx; }; // a distance, on the screen
    auto px = [&](const dvec3& p) { return mid + pan_ + flat(p - middle_); };
    // Keeps up with another body from now on; nothing moves on the screen for that.
    auto follow = [&](int i, bool asked) {
        middle_ = place[fi] + lag_;
        pan_ += flat(place[i] - middle_);
        lag_ = dvec3(0.0);
        fi = i, focus_ = S.bodies[i].id, asked_ = asked;
        middle_ = place[i];
    };
    // Shifts what is followed into the middle, smoothly.
    auto toMiddle = [&] {
        lag_ += (right * -pan_.x + up * pan_.y) * perPx;
        pan_ = dvec2(0.0);
    };
    if (wantWhole_) {
        // Out to the last planet or belt; the comets come from farther still.
        double reach = 0;
        for (size_t i = 0; i < N; i++)
            if (const Body& b = S.bodies[i]; b.alive && b.level == 1 && b.type != BodyType::Star && b.type != BodyType::Comet) reach = std::max(reach, b.small ? b.sma : b.sma * (1.0 + b.ecc));
        if (reach <= 0)
            for (size_t i = 1; i < N; i++) reach = std::max(reach, std::min(S.bodies[i].sma, 30.0 * AU));
        spanTo_ = std::max(reach, 0.05 * AU) * 2.25;
        follow(0, true);
        if (span_ <= 0) span_ = spanTo_, pan_ = dvec2(0.0);
        toMiddle();
        zoomAt_ = dvec2(0.0);
        wantWhole_ = false;
    }
    if (wanted_) {
        if (int i = S.findById(wanted_); i >= 0) {
            follow(i, true);
            toMiddle();
            zoomAt_ = dvec2(0.0);
            if (wantSpan_ > 0) spanTo_ = wantSpan_;
        }
        wanted_ = 0;
    }
    // As in the sky: the left button drags the picture along, the right one turns it, round what
    // is selected.
    auto drag = [&](ImGuiMouseButton k) { return held && ImGui::IsMouseDown(k) && io.MouseDragMaxDistanceSqr[k] > 9.0f; };
    const bool shifting = drag(ImGuiMouseButton_Left) || drag(ImGuiMouseButton_Middle), dragging = shifting || drag(ImGuiMouseButton_Right);
    if (shifting) {
        pan_ += dvec2(io.MouseDelta.x, io.MouseDelta.y);
        zoomAt_ += dvec2(io.MouseDelta.x, io.MouseDelta.y);
    } else if (dragging) {
        middle_ = place[fi] + lag_;
        // Round the body selected if it is to be seen, or else the place in the middle of the window.
        dvec3 pivot = middle_ + (right * -pan_.x + up * pan_.y) * perPx;
        const dvec3 look = glm::cross(right, up);
        if (double k = glm::dot(look, north_); std::abs(k) > 0.15) pivot -= look * (glm::dot(pivot - place[fi], north_) / k);
        if (int s = c.selected ? S.findById(c.selected) : -1; s >= 0)
            if (dvec2 p = px(place[s]); p.x > at.x && p.x < end.x && p.y > at.y && p.y < end.y) pivot = place[s];
        const dvec2 before = px(pivot);
        yaw_ -= io.MouseDelta.x * 0.3;
        pitch_ = std::clamp(pitch_ + io.MouseDelta.y * 0.3, -90.0, 90.0);
        turn();
        pan_ += before - px(pivot);
        zoomAt_ = pan_;
    }
    const double least = std::min(S.bodies[fi].radius * 3.0, 1e8), most = 4e4 * AU;
    int under = -1; // a body under the cursor, found further down in the frame before
    if (hover_) under = S.findById(hover_);
    if (over && io.MouseWheel != 0.0f) {
        // Zooms in on what is under the cursor; on a body, the view goes along with it from then on.
        if (io.MouseWheel > 0 && under >= 0 && under != fi) follow(under, false);
        spanTo_ *= std::pow(0.8, (double)io.MouseWheel);
        // (One put in the middle on purpose stays there.)
        const bool centred = under < 0 && fi > 0 && asked_ && glm::length(pan_) < 0.5;
        zoomAt_ = centred || (under >= 0 && under == fi) ? pan_ : mouse - mid;
    }
    spanTo_ = std::clamp(spanTo_, least, most);
    const double ease = 1.0 - std::exp(-io.DeltaTime * 9.0), before = span_;
    span_ = std::exp(lerpd(std::log(span_), std::log(spanTo_), ease));
    if (std::abs(span_ / spanTo_ - 1.0) < 1e-4) span_ = spanTo_;
    pan_ = zoomAt_ + (pan_ - zoomAt_) * (before / span_);
    perPx = span_ / size.y;
    lag_ *= 1.0 - ease;
    if (glm::length(lag_) < perPx * 0.2) lag_ = dvec3(0.0);
    middle_ = place[fi] + lag_;
    // Zoomed out from a body one had come upon: with what it goes round instead.
    if (fi > 0 && !asked_ && span_ > 6.0 * S.bodies[fi].sma) follow(std::max(S.bodies[fi].parent, 0), false);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(at, end, true);
    dl->AddRectFilled(at, end, IM_COL32(7, 9, 14, 255));

    // A line, cut to the window while still in doubles (it may go on for billions of pixels).
    auto line = [&](dvec2 a, dvec2 b, ImU32 col, float w) {
        double t0 = 0, t1 = 1;
        const dvec2 d = b - a, lo(at.x - 4.0, at.y - 4.0), hi(end.x + 4.0, end.y + 4.0);
        for (int k = 0; k < 2; k++) {
            if (d[k] == 0) {
                if (a[k] < lo[k] || a[k] > hi[k]) return;
                continue;
            }
            double u = (lo[k] - a[k]) / d[k], v = (hi[k] - a[k]) / d[k];
            t0 = std::max(t0, std::min(u, v)), t1 = std::min(t1, std::max(u, v));
        }
        if (t0 >= t1) return;
        dvec2 p = a + d * t0, q = a + d * t1;
        dl->AddLine(ImVec2((float)p.x, (float)p.y), ImVec2((float)q.x, (float)q.y), col, w);
    };
    // An ellipse m + u cos E + v sin E on the screen, once round from E0 backwards, in pieces as
    // fine as it takes; tone(0..1): its colour along the way.
    auto ellipse = [&](const dvec2& m, const dvec2& u, const dvec2& v, double E0, auto&& tone, float w) {
        auto on = [&](double E) { return m + u * std::cos(E) + v * std::sin(E); };
        auto piece = [&](auto&& self, double Ea, const dvec2& a, double Eb, const dvec2& b, int deep) -> void {
            const double Em = 0.5 * (Ea + Eb);
            const dvec2 half = on(Em), bow = glm::abs(half - (a + b) * 0.5) * 1.02;
            if (std::max(a.x, b.x) + bow.x < at.x || std::min(a.x, b.x) - bow.x > end.x || std::max(a.y, b.y) + bow.y < at.y || std::min(a.y, b.y) - bow.y > end.y) return;
            if (deep >= 22 || bow.x + bow.y < 0.3) {
                line(a, b, tone((E0 - Em) / TAU), w);
                return;
            }
            self(self, Ea, a, Em, half, deep + 1);
            self(self, Em, half, Eb, b, deep + 1);
        };
        const int K = 48;
        dvec2 last = on(E0);
        for (int k = 1; k <= K; k++) {
            double E = E0 - TAU * k / K;
            dvec2 p = on(E);
            piece(piece, E + TAU / K, last, E, p, 0);
            last = p;
        }
    };

    // ---- Rings of distance, in the plane
    std::vector<std::pair<ImVec2, std::string>> marks;
    for (double au : {0.01, 0.03, 0.1, 0.3, 1.0, 3.0, 10.0, 30.0, 100.0, 300.0, 1000.0, 3000.0, 10000.0}) {
        const double r = au * AU;
        if (r > span_ * 1.6 || r < perPx * 26.0) continue;
        ellipse(px(dvec3(0.0)), flat(east_ * r), flat(other * r), 0.0, [](double) { return IM_COL32(60, 74, 100, 70); }, 1.0f);
        char t[24];
        snprintf(t, sizeof t, "%g AU", au);
        dvec2 p = px(-ahead * r); // (on the side towards the viewer)
        marks.push_back({ImVec2((float)std::clamp(p.x, -1e5, 1e5) + 4, (float)std::clamp(p.y, -1e5, 1e5) + 2), t});
    }

    // ---- What shows, where, how large; and what is under the cursor
    auto shown = [&](size_t i) {
        const Body& b = S.bodies[i];
        if (!b.alive) return false;
        if (b.id == c.selected || (int)i == fi) return true;
        if (isMoon(b)) return moons_ && b.sma / perPx > (b.small ? 26.0 : 9.0);
        if (b.type == BodyType::Comet) return comets_;
        if (b.small) return asteroids_;
        return true;
    };
    auto inside = [&](const dvec2& p, double r) { return p.x > at.x - r && p.x < end.x + r && p.y > at.y - r && p.y < end.y + r; };
    double inner = 1e300; // the closest orbit round the star
    for (int i : S.heavy())
        if (const Body& b = S.bodies[i]; b.level == 1 && b.type != BodyType::Star) inner = std::min(inner, b.sma);
    int hot = -1;
    double hotD = 1e9;
    std::vector<dvec2> spot(N);
    std::vector<float> disc(N, 0.0f);
    std::vector<char> show(N, 0);
    for (size_t i = 0; i < N; i++) {
        const Body& b = S.bodies[i];
        if (!(show[i] = shown(i))) continue;
        spot[i] = px(place[i]);
        const double real = b.radius / perPx, orbit = (b.type == BodyType::Star ? (i == 0 ? inner : 1e300) : b.sma) / perPx;
        // As large as they are, or else a dot, smaller where they crowd.
        double dot = b.type == BodyType::Star ? 8.0 : b.type == BodyType::GasGiant ? 5.6 : b.type == BodyType::IceGiant ? 5.0 : b.level == 2 ? 2.8 : 4.0;
        if (b.type == BodyType::Comet) dot = 2.4;
        else if (b.small) dot = std::clamp(0.62 + 0.27 * std::log10(b.radius / 1e3), 0.6, 1.6);
        else dot = std::clamp(orbit * (b.type == BodyType::Star ? 0.45 : 0.28), std::min(dot, b.type == BodyType::Star ? 3.0 : 1.9), dot);
        disc[i] = (float)std::clamp(real, dot, 3000.0);
        if (over && !dragging) {
            double d = glm::length(mouse - spot[i]) - disc[i];
            const double behind = b.small ? 5.0 : b.level == 2 ? 2.0 : 0.0; // (planets first)
            if (d < (b.small ? 6.0 : 10.0) && d + behind < hotD) hotD = d + behind, hot = (int)i;
        }
    }
    hover_ = hot >= 0 ? S.bodies[hot].id : 0;
    // Of the asteroids the largest few in view stand out, with name and orbit; more of them the
    // closer one looks.
    std::vector<char> known(N, 0);
    {
        int left = 6 + (int)std::clamp(5.0 * std::log2(40.0 * AU / span_), 0.0, 14.0);
        std::vector<std::pair<double, int>> big;
        for (size_t i = 0; i < N; i++)
            if (const Body& b = S.bodies[i]; show[i] && b.small && b.type != BodyType::Comet && !isMoon(b) && inside(spot[i], 0)) big.push_back({-b.radius, (int)i});
        std::partial_sort(big.begin(), big.begin() + std::min<size_t>(left, big.size()), big.end());
        for (size_t k = 0; k < std::min<size_t>(left, big.size()); k++) known[big[k].second] = 1;
    }

    // ---- Orbits
    for (size_t i = 1; i < N; i++) {
        const Body& b = S.bodies[i];
        if (!show[i]) continue;
        const bool picked = b.id == c.selected || (int)i == hot, rock = b.small && b.type != BodyType::Comet && !isMoon(b);
        if (rock && !picked && !known[i]) continue;
        const float strong = picked ? 1.0f : b.type == BodyType::Comet ? 0.42f : rock ? 0.22f : b.small ? 0.30f : isMoon(b) ? 0.55f : 0.75f, w = picked ? 1.8f : b.small ? 1.0f : 1.3f;
        const ImU32 base = picked ? IM_COL32(255, 214, 90, 255) : b.type == BodyType::Comet ? IM_COL32(110, 220, 200, 255) : b.small ? IM_COL32(190, 165, 135, 255) : isMoon(b) ? IM_COL32(170, 176, 190, 255) : IM_COL32(110, 160, 235, 255);
        auto tone = [&](double k) { return (base & 0x00FFFFFFu) | ((ImU32)(255.0 * std::clamp(strong * k, 0.0, 1.0)) << 24); };
        dvec3 centre(0.0), vel(0.0);
        double M = 0;
        if (b.parent >= 0) centre = S.bodies[b.parent].pos, vel = S.bodies[b.parent].vel, M = S.bodies[b.parent].mass;
        else {
            for (int k : S.stars()) centre += S.bodies[k].pos * S.bodies[k].mass, vel += S.bodies[k].vel * S.bodies[k].mass, M += S.bodies[k].mass;
            centre /= M, vel /= M;
        }
        double a, e;
        dvec3 peri, nrm;
        const dvec3 rel = b.pos - centre;
        if (S.osculating((int)i, a, e, peri, nrm) && e < 1.0) {
            const dvec3 q = glm::cross(nrm, peri);
            const double thin = std::sqrt(1.0 - e * e), E0 = std::atan2(glm::dot(rel, q) / thin, glm::dot(rel, peri) + a * e);
            // Brightest where the body has just been.
            ellipse(px(centre - star - peri * (a * e)), flat(peri * a), flat(q * (a * thin)), E0, [&](double u) { return tone(0.35 + 0.65 * std::pow(std::clamp(1.0 - u, 0.0, 1.0), 1.6)); }, w);
        } else {
            // Not bound: where it comes from and where it goes.
            const double r0 = glm::length(rel), step = 0.05 * std::sqrt(r0 * r0 * r0 / (G * M));
            for (int way = -1; way <= 1; way += 2) {
                dvec3 r = rel, v = b.vel - vel;
                dvec2 last = px(centre + r - star);
                for (int k = 0; k < 120; k++) {
                    keplerDrift(G * M, r, v, way * step * (1.0 + k * 0.4));
                    dvec2 p = px(centre + r - star);
                    line(last, p, tone(way < 0 ? 0.9 : 0.4), 1.2f);
                    last = p;
                }
            }
        }
    }

    // ---- The bodies, small ones first
    for (int pass = 0; pass < 2; pass++)
        for (size_t i = 0; i < N; i++) {
            const Body& b = S.bodies[i];
            const float r = disc[i];
            if (!show[i] || (b.small ? 0 : 1) != pass || !inside(spot[i], r + 1500.0)) continue;
            const ImVec2 p((float)spot[i].x, (float)spot[i].y);
            const bool picked = b.id == c.selected || (int)i == hot;
            if (b.small && b.type != BodyType::Comet && r < 2.0f && !picked) {
                if (inside(spot[i], 2.0)) dl->AddRectFilled(ImVec2(p.x - r, p.y - r), ImVec2(p.x + r, p.y + r), colourOf(b, std::clamp(0.35f + 0.35f * r, 0.0f, 1.0f)));
                continue;
            }
            if (b.type == BodyType::Star) {
                for (int k = 5; k >= 1; k--) dl->AddCircleFilled(p, r + k * k * std::min(r, 8.0f) * 0.16f, colourOf(b, 0.055f));
                dl->AddCircleFilled(p, r, colourOf(b));
                if (picked) dl->AddCircle(p, r + 5.0f, IM_COL32(255, 214, 90, 230), 0, 1.5f);
                continue;
            }
            const double D = glm::length(place[i]);
            const dvec3 away = D > 0 ? place[i] / D : dvec3(0.0); // from the star
            dvec2 out2 = flat(away) * perPx;
            if (b.type == BodyType::Comet) {
                // Its tail: as long as it is, or long enough to be noticed.
                const double act = cometActivity(S.irradiance(b.pos)) * b.active;
                if (act > 1e-3) {
                    const double dust = act * std::pow(b.radius / 3e3, 2.0);
                    const double real = 4.0e10 * std::pow(std::clamp(dust, 0.02, 40.0), 0.3) * std::clamp(std::sqrt(D / AU), 0.3, 1.2) / perPx;
                    const dvec2 d = out2 * std::max(real, 9.0 + 24.0 * smoothstepd(-7.0, 2.0, std::log(act)));
                    for (int k = 0; k < 16; k++) line(spot[i] + d * (k / 16.0), spot[i] + d * ((k + 1) / 16.0), IM_COL32(130, 190, 255, 210 - k * 13), 2.6f - k * 0.1f);
                }
            }
            dl->AddCircleFilled(p, r, colourOf(b));
            if (r > 3.5f) {
                // Its night side.
                if (glm::length(out2) > 1e-3) {
                    float ang = (float)std::atan2(out2.y, out2.x);
                    dl->PathArcTo(p, r + 0.3f, ang - (float)PI / 2, ang + (float)PI / 2, 0);
                    dl->PathFillConvex(IM_COL32(4, 6, 12, 150));
                }
            }
            if (b.rings) {
                const double R = r * 0.5 * (b.ringInner + b.ringOuter) / b.radius * perPx;
                ImU32 col = IM_COL32((int)(b.ringColor.r * 255), (int)(b.ringColor.g * 255), (int)(b.ringColor.b * 255), 190);
                ellipse(spot[i], flat(b.axisFrame * dvec3(1, 0, 0) * R), flat(b.axisFrame * dvec3(0, 1, 0) * R), 0.0, [&](double) { return col; }, std::max(1.2f, r * 0.22f));
            }
            if (picked) dl->AddCircle(p, r + 5.0f, IM_COL32(255, 214, 90, 230), 0, 1.5f);
        }
    // Us.
    if (dvec3 cam = c.camera - star; glm::length(cam) < 2000.0 * AU) {
        dvec2 q = px(cam);
        if (inside(q, 40.0)) {
            ImVec2 p((float)q.x, (float)q.y);
            dl->AddTriangleFilled(ImVec2(p.x, p.y - 7), ImVec2(p.x - 5, p.y - 16), ImVec2(p.x + 5, p.y - 16), IM_COL32(255, 80, 50, 235));
            if (names_) dl->AddText(ImVec2(p.x - ImGui::CalcTextSize("You").x * 0.5f, p.y - 31), IM_COL32(255, 120, 95, 220), "You");
        }
    }
    // ---- Names, the weightiest first, as long as there is room
    {
        std::vector<ImVec4> taken;
        std::vector<std::pair<double, int>> order;
        for (size_t i = 0; i < N; i++) {
            const Body& b = S.bodies[i];
            const bool must = (int)i == hot || b.id == c.selected;
            if (!show[i] || (!names_ && !must) || !inside(spot[i], 0)) continue;
            if (b.small && b.type != BodyType::Comet && !isMoon(b) && !must && !known[i]) continue;
            double w = (int)i == hot ? 100 : must ? 90 : b.type == BodyType::Star ? 80 : b.level == 1 && !b.small ? 60 + std::log10(b.mass) * 0.1 : b.type == BodyType::Comet ? 40 + 10 * std::min(cometActivity(S.irradiance(b.pos)), 1.0) : b.small ? 10 + std::log10(b.radius) : 30 + std::log10(b.mass) * 0.1;
            order.push_back({-w, (int)i});
        }
        std::sort(order.begin(), order.end());
        auto room = [&](const ImVec4& q) {
            for (const ImVec4& o : taken)
                if (q.x < o.z && q.z > o.x && q.y < o.w && q.w > o.y) return false;
            return true;
        };
        for (auto& [w, i] : order) {
            const Body& b = S.bodies[i];
            const bool must = i == hot || b.id == c.selected;
            ImVec2 s = ImGui::CalcTextSize(b.name.c_str()), p((float)spot[i].x + disc[i] + 5, (float)spot[i].y - s.y * 0.5f);
            ImVec4 q(p.x - 2, p.y - 1, p.x + s.x + 2, p.y + s.y + 1);
            if (!room(q) && !must) continue;
            taken.push_back(q);
            dl->AddText(ImVec2(p.x + 1, p.y + 1), IM_COL32(0, 0, 0, 200), b.name.c_str());
            dl->AddText(p, must ? IM_COL32(255, 220, 110, 255) : b.type == BodyType::Comet ? IM_COL32(150, 235, 215, 220) : b.small ? IM_COL32(190, 176, 155, 170) : b.level == 2 ? IM_COL32(190, 195, 205, 200) : IM_COL32(185, 215, 255, 240), b.name.c_str());
        }
        for (auto& [p, t] : marks) {
            ImVec2 s = ImGui::CalcTextSize(t.c_str());
            if (room(ImVec4(p.x, p.y, p.x + s.x, p.y + s.y))) dl->AddText(p, IM_COL32(90, 106, 136, 150), t.c_str());
        }
    }
    dl->PopClipRect();
    dl->AddRect(at, end, IM_COL32(60, 70, 90, 160));

    // ---- Picking, as in the sky: a click selects, or nothing; a double click goes there.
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
        ImGui::EndTooltip();
    }
    if (let && over && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && io.MouseDragMaxDistanceSqr[0] <= 9.0f) {
        out.picked = true;
        out.select = hot >= 0 ? S.bodies[hot].id : 0;
        out.visit = hot >= 0 && c.clicks == 2;
    }

    // ---- Beside it: the list of all there is
    ImGui::SetCursorScreenPos(ImVec2(end.x + 10, at.y));
    ImGui::BeginChild("##bodies", ImVec2(0, size.y));
    c.list();
    ImGui::EndChild();
    ImGui::SetCursorScreenPos(ImVec2(at.x, end.y + 4));
    ImGui::TextDisabled("Click: select   Double click or G: go there   Left drag: shift   Right drag: turn   Wheel: zoom   C: put the selection in the middle   V or Esc: close");
    ImGui::End();
    return out;
}
