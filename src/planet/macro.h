// Planet-scale ("macro") generation on the CPU: a cube map of elevation and
// climate built from plate tectonics and noise, then shaped by hydrology
// (depression filling, flow accumulation, stream-power erosion), producing
// lakes and a river network that the GPU terrain generator carves in detail.
#pragma once

#include "core/math.h"
#include "system/body.h"
#include "planet/shared.h"
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>

struct RiverSeg {
    dvec3 p0, p1;        // endpoint directions (unit vectors, body frame)
    dvec3 prev, next;    // neighbours along the river for smooth curves
    float w0, w1;        // width (m)
    float l0, l1;        // water surface level (m), never rising downstream
    float s0 = 0, s1 = 0;// distance along the river from its source (m)
    float u0 = 0, u1 = 0;// the same in channel widths (integral of ds / width): smooth
                         // coordinates for features scaled to the river's size
    float winding = 0.7f;// how far bends typically turn off the way of the valley (rad)
    int halfWaves = 1;   // bends along the segment (it starts and ends on the valley's line)
    float side = 1;      // which way the first bend goes (carries on downstream)
    float meander = 0;   // farthest it strays from that line (m)
    float band0 = 0, band1 = 0; // half-width (m) of the land a delta distributary builds,
                         // or of the wetland an inland delta floods, at the ends
    int kind = 0;        // RiverKind
    float sink = 0;      // radius (m) of a sinkhole the river vanishes into at p1
    // Levels at even steps from p0 to p1, fitted to the ground beside the river.
    static constexpr int NLEV = 16;
    float lev[NLEV + 1] = {};
    bool fitted = false;
    float cut = 0;       // most that the river changes the ground (m): what leaving it out would show
    float levelAt(double t) const {
        if (!fitted) return (float)(l0 + (l1 - l0) * t);
        double x = t * NLEV;
        int k = x < 0.0 ? 0 : x >= NLEV ? NLEV - 1 : (int)x;
        return (float)(lev[k] + (lev[k + 1] - lev[k]) * (x - k));
    }
    // The course without its meanders: Catmull-Rom through prev, p0, p1, next (not normalised).
    dvec3 course(double t) const {
        double t2 = t * t, t3 = t2 * t;
        return 0.5 * ((2.0 * p0) + (-prev + p1) * t + (2.0 * prev - 5.0 * p0 + 4.0 * p1 - next) * t2 + (-prev + 3.0 * p0 - 3.0 * p1 + next) * t3);
    }
    uint32_t seed;
};

enum RiverKind : int {
    RIVER_CHANNEL = 0,   // an ordinary river
    RIVER_DELTA = 1,     // delta distributary: builds a low plain into the sea or a lake
    RIVER_WETLAND = 2,   // inland delta: spreads into marsh and pools and dries up
    RIVER_DRY = 3,       // dry wash below a river that dried up
    RIVER_KARST = 4,     // dry valley above an underground karst river
};

// How a river ends (for the riverend script command and statistics).
enum RiverEnd : int {
    END_ESTUARY = 0, END_DELTA_LOBATE, END_DELTA_BIRDSFOOT, END_DELTA_CUSPATE, END_DELTA_TIDAL,
    END_LAKE_DELTA, END_SALT_LAKE, END_SALT_PAN, END_INLAND_DELTA, END_DRIES_UP, END_SINKHOLE, END_COUNT
};
const char* riverEndName(int e);

struct RiverMouth {
    int end;             // RiverEnd
    dvec3 at;            // where it happens (unit direction)
    dvec3 axis;          // downstream direction there (unit tangent)
    float width;         // river width arriving (m)
    float size;          // extent of the delta, fan or wash (m)
};

// What a map of the world tells about it (see src/app/world_map.cpp).
struct Geography {
    struct River {
        std::string name;
        std::vector<dvec3> path; // from the source to the mouth, along the main stem
        double length = 0;       // of the valley (m)
        double area = 0;         // land it drains (m^2)
        float width = 0;         // at the mouth (m)
        int into = 0;            // 0 the sea, 1 a lake, 2 another river, 3 dries up or ends inland
    };
    struct Basin {
        std::string name;        // that of its longest river, if it has a named one
        double area = 0;         // m^2
        dvec3 outlet{0};
        bool inland = false;     // never reaches the sea
        int river = -1;
    };
    struct Lake {
        std::string name;
        double area = 0;         // m^2
        float level = 0;         // m
        dvec3 at{0};
        bool salt = false;
    };
    std::vector<River> rivers;   // longest first
    std::vector<Basin> basins;   // largest first
    std::vector<Lake> lakes;     // largest first
    // For each cell of the drainage map (6 faces of N x N): its basin (-1 the sea), its
    // tectonic plate, and what happens at the plate boundary there (-100 parting .. 100 colliding).
    std::vector<int> basinOf;
    std::vector<uint8_t> plateOf;
    std::vector<int8_t> plateEdge;
    int plates = 0;
    double landShare = 0;        // of the surface
    double landArea = 0;         // m^2
};

struct GpuRiverSeg {     // std430 layout used by the chunk generator
    vec4 a;              // xyz: start offset from chunk centre direction, w: width (m)
    vec4 b;              // xyz: end offset, w: width
    vec4 lv;             // x, y: water level at the ends; z, w: distance along the river in widths
    vec4 ex;             // x, y: delta / wetland band at the ends (m); z: kind; w: sinkhole radius at b (m)
};

class PlanetMacro {
public:
    static constexpr int PAD = 4;
    static constexpr int NB = 48; // river bins per face side
    int N = 256;
    int S = 260;
    int kMacro = 7;
    bool hydrology = false;
    bool hasSea = false;
    float minH = 0, maxH = 0;
    float minSurf = 0;     // lowest rendered surface: max(ground, water), before detail
    sh::Shape shape;
    // Interleaved RGBA, (6 * S * S) texels each, with PAD texels of border per face.
    std::vector<float> d0; // elevation, water level, lake mask, level of the nearest lake
    std::vector<float> d1; // temperature C, moisture, roughness, extra
    std::vector<float> d2; // salt (brine lakes, salt pans), marsh, karst, country along rivers
    std::vector<RiverSeg> rivers;
    std::vector<RiverMouth> mouths;
    Geography geo;
    std::vector<std::vector<uint32_t>> bins; // [face * NB * NB]
    // Ground level for the cloud base: 6 GL cube faces of ELEV_N^2, metres. The
    // level of the land for a hundred kilometres around, so that plateaus lift the
    // clouds while peaks stand up into them; higher over dry country, where air
    // must rise farther before it condenses.
    static constexpr int ELEV_N = 256;
    std::vector<float> elevCube;
    float elevMax = 0;
    // What the wind meets, on the same faces: mean ground or sea level (m), climate
    // moisture (0..1), temperature (C), and how far peaks stand above the mean (m).
    std::vector<vec4> reliefCube;
    // Seas and lakes, on the same faces: how much of the texel is water, and the
    // yearly mean temperature of that water (C), with the warm and cold currents
    // along the coasts.
    std::vector<vec2> seaCube;
    // Those maps at a direction.
    float weatherGround(const dvec3& dir) const;
    vec4 relief(const dvec3& dir) const;
    vec2 sea(const dvec3& dir) const;
    // Radius of the cloud base above a direction: the set height, or ~700 m above
    // high ground.
    double cloudBaseR(const dvec3& dir, double radius, double cloudHeight) const {
        return radius + std::max(cloudHeight, (double)weatherGround(dir) + 700.0);
    }
    // River segments around the last point height() looked up (camera queries
    // repeat from frame to frame).
    mutable std::mutex riverCacheMutex;
    mutable int riverCacheFace = -1;
    mutable double riverCacheA = 0, riverCacheB = 0;
    mutable float riverCacheTexel = -1.0f;
    mutable dvec3 riverCacheRef{0.0};
    mutable std::vector<GpuRiverSeg> riverCache;

    size_t idx(int f, int x, int y) const { return ((size_t)f * S + (y + PAD)) * S + (x + PAD); }
    // Bicubic B-spline sample of the maps at a body-frame direction.
    void sample(const dvec3& dir, vec4& o0, vec4& o1) const;
    void sample(const dvec3& dir, vec4& o0, vec4& o1, vec4& o2) const;
    // Terrain height (m above datum) with full detail, and the water level there.
    // Surface height (m above the datum) as the chunk generator makes it. rivers:
    // include channels and valleys (slower; off for coarse bounds).
    // surfClass: + salt or pale sediment, - marsh (as the shading gets it).
    bool overSea(const dvec3& dir) const {
        vec4 a, b;
        sample(dir, a, b);
        return hasSea && a.x < 0.0f;
    }
    double height(const dvec3& dir, double* water = nullptr, float texelM = 0.0f, int kLimit = 99, bool rivers = true,
                  float* surfClass = nullptr) const;
    // The parts height() at a point is made of, in words (for finding out why it jumps).
    std::string explain(const dvec3& dir) const;
    // River sub-segments relevant to a chunk, as offsets from centerDir.
    // subdivChunk: chunk size (m) whose meander subdivision to use; < 0: this region's.
    void chunkRivers(int face, double a0, double a1, double b0, double b1, double texelM, const dvec3& centerDir,
                     double radius, std::vector<GpuRiverSeg>& out, double subdivChunk = -1.0) const;
};

std::shared_ptr<PlanetMacro> generatePlanetMacro(const Body& b, const std::atomic<bool>* cancel = nullptr);
sh::Shape planetShape(const Body& b, int kMacro);
int planetMaxOctave(double radius);
