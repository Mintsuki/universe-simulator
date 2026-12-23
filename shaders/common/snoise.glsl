// Noise primitives shared verbatim between GLSL and C++ (src/planet/shared.cpp
// includes this file). Keep to the common subset: explicit float literals with
// an f suffix, no swizzles, no in/out qualifiers, no arrays.
//
// Hashing uses only float arithmetic on small integers (a mod-289 permutation
// polynomial), which is exact in IEEE single precision. 32-bit integer hashes
// were miscompiled on some GPU stacks, and float math also keeps the CPU and
// GPU results identical.
//
// Every function takes a lattice base (integer-valued, already reduced mod 289)
// plus a small float offset, so callers can evaluate very high frequencies
// without float precision loss: the sample point is base + p. Seeds are
// integer-valued floats in [0, 289).

float mod289f(float x) { return x - floor((x + 0.5f) * (1.0f / 289.0f)) * 289.0f; }

float permute289(float x) { return mod289f((x * 34.0f + 10.0f) * x); }

// The offsets (multiples of 289) keep the arguments positive: lattice points of a
// chunk may lie below zero, and some GPU stacks get the floor of a small
// negative number wrong, which gave the same crater two shapes in two chunks.
float hash3f(vec3 c, float seed) {
    float h = permute289(mod289f(c.x + seed + 578.0f));
    h = permute289(mod289f(h + c.y + 578.0f));
    return permute289(mod289f(h + c.z + 578.0f));
}

vec3 hashGrad(vec3 c, float seed) {
    float h = hash3f(c, seed);
    return vec3(mod289f(h * 7.0f + 3.0f), mod289f(h * 13.0f + 5.0f), mod289f(h * 29.0f + 11.0f)) * (1.0f / 144.0f) -
           vec3(1.0f);
}

vec3 hashVec(vec3 c, float seed) {
    float h = hash3f(c, seed);
    float h2 = permute289(mod289f(h + 101.0f));
    float h3 = permute289(mod289f(h2 + 37.0f));
    return vec3(h, h2, h3) * (1.0f / 289.0f);
}

// Gradient noise with analytic derivatives: returns (value, d/dx, d/dy, d/dz).
vec4 gnoised(vec3 base, vec3 p, float seed) {
    vec3 fl = floor(p);
    vec3 i = base + fl;
    vec3 f = p - fl;
    vec3 u = f * f * f * (f * (f * 6.0f - vec3(15.0f)) + vec3(10.0f));
    vec3 du = 30.0f * f * f * (f * (f - vec3(2.0f)) + vec3(1.0f));
    vec3 ga = hashGrad(i + vec3(0.0f, 0.0f, 0.0f), seed);
    vec3 gb = hashGrad(i + vec3(1.0f, 0.0f, 0.0f), seed);
    vec3 gc = hashGrad(i + vec3(0.0f, 1.0f, 0.0f), seed);
    vec3 gd = hashGrad(i + vec3(1.0f, 1.0f, 0.0f), seed);
    vec3 ge = hashGrad(i + vec3(0.0f, 0.0f, 1.0f), seed);
    vec3 gf = hashGrad(i + vec3(1.0f, 0.0f, 1.0f), seed);
    vec3 gg = hashGrad(i + vec3(0.0f, 1.0f, 1.0f), seed);
    vec3 gh = hashGrad(i + vec3(1.0f, 1.0f, 1.0f), seed);
    float va = dot(ga, f - vec3(0.0f, 0.0f, 0.0f));
    float vb = dot(gb, f - vec3(1.0f, 0.0f, 0.0f));
    float vc = dot(gc, f - vec3(0.0f, 1.0f, 0.0f));
    float vd = dot(gd, f - vec3(1.0f, 1.0f, 0.0f));
    float ve = dot(ge, f - vec3(0.0f, 0.0f, 1.0f));
    float vf = dot(gf, f - vec3(1.0f, 0.0f, 1.0f));
    float vg = dot(gg, f - vec3(0.0f, 1.0f, 1.0f));
    float vh = dot(gh, f - vec3(1.0f, 1.0f, 1.0f));
    float k1 = vb - va, k2 = vc - va, k3 = ve - va;
    float k4 = va - vb - vc + vd, k5 = va - vc - ve + vg, k6 = va - vb - ve + vf;
    float k7 = -va + vb + vc - vd + ve - vf - vg + vh;
    float v = va + u.x * k1 + u.y * k2 + u.z * k3 + u.x * u.y * k4 + u.y * u.z * k5 + u.z * u.x * k6 + u.x * u.y * u.z * k7;
    vec3 d = ga + u.x * (gb - ga) + u.y * (gc - ga) + u.z * (ge - ga) + u.x * u.y * (ga - gb - gc + gd) +
             u.y * u.z * (ga - gc - ge + gg) + u.z * u.x * (ga - gb - ge + gf) +
             u.x * u.y * u.z * (-ga + gb + gc - gd + ge - gf - gg + gh);
    d += du * vec3(k1 + u.y * k4 + u.z * k6 + u.y * u.z * k7,
                   k2 + u.z * k5 + u.x * k4 + u.z * u.x * k7,
                   k3 + u.x * k6 + u.y * k5 + u.x * u.y * k7);
    return vec4(v, d.x, d.y, d.z);
}

float gnoise(vec3 base, vec3 p, float seed) {
    vec3 fl = floor(p);
    vec3 i = base + fl;
    vec3 f = p - fl;
    vec3 u = f * f * f * (f * (f * 6.0f - vec3(15.0f)) + vec3(10.0f));
    float va = dot(hashGrad(i + vec3(0.0f, 0.0f, 0.0f), seed), f - vec3(0.0f, 0.0f, 0.0f));
    float vb = dot(hashGrad(i + vec3(1.0f, 0.0f, 0.0f), seed), f - vec3(1.0f, 0.0f, 0.0f));
    float vc = dot(hashGrad(i + vec3(0.0f, 1.0f, 0.0f), seed), f - vec3(0.0f, 1.0f, 0.0f));
    float vd = dot(hashGrad(i + vec3(1.0f, 1.0f, 0.0f), seed), f - vec3(1.0f, 1.0f, 0.0f));
    float ve = dot(hashGrad(i + vec3(0.0f, 0.0f, 1.0f), seed), f - vec3(0.0f, 0.0f, 1.0f));
    float vf = dot(hashGrad(i + vec3(1.0f, 0.0f, 1.0f), seed), f - vec3(1.0f, 0.0f, 1.0f));
    float vg = dot(hashGrad(i + vec3(0.0f, 1.0f, 1.0f), seed), f - vec3(0.0f, 1.0f, 1.0f));
    float vh = dot(hashGrad(i + vec3(1.0f, 1.0f, 1.0f), seed), f - vec3(1.0f, 1.0f, 1.0f));
    return mix(mix(mix(va, vb, u.x), mix(vc, vd, u.x), u.y), mix(mix(ve, vf, u.x), mix(vg, vh, u.x), u.y), u.z);
}

// Bowl-shaped impact crater with raised rim and ejecta blanket; d is distance
// in crater radii. Returns height in crater radii.
float craterShape(float d, float depth, float rim) {
    if (d > 2.6f) return 0.0f;
    float bowl = max(d * d - 1.0f, -0.65f) * depth;
    float inside = 1.0f - smoothstep(0.85f, 1.05f, d);
    float r = rim * exp(-(d - 1.0f) * (d - 1.0f) * 28.0f);
    // (Inside the rim the blanket tapers off: cut at the crest it would leave a ledge.)
    float fall = d > 1.0f ? 1.0f / (d * d * d) : smoothstep(0.75f, 1.0f, d);
    float ejecta = rim * 0.35f * fall * (1.0f - smoothstep(1.8f, 2.6f, d));
    return bowl * inside + r + ejecta;
}

// One octave of craters on a 3D lattice: returns (height, freshness mask of young
// craters and the ejecta around them).
vec2 craterLayer(vec3 base, vec3 p, float seed, float density) {
    vec3 fl = floor(p);
    vec3 c0 = base + fl;
    vec3 f = p - fl;
    float h = 0.0f;
    float mask = 0.0f;
    for (int dz = -1; dz <= 1; dz++) {
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                vec3 o = vec3(float(dx), float(dy), float(dz));
                vec3 c = c0 + o;
                vec3 hv = hashVec(c, seed);
                if (hv.x > density) continue;
                vec3 j = hashVec(c, mod289f(seed + 77.0f));
                vec3 center = o + j;
                float R = 0.22f + 0.28f * hv.y;
                float dist = length(f - center);
                float d = dist / R;
                if (d < 2.6f && dist < 1.0f) {
                    float freshness = hv.z;
                    // Only the neighbouring cells are searched, so the ejecta must end within
                    // one cell or they would break off in a step along the lattice.
                    float edge = 1.0f - smoothstep(0.8f, 1.0f, dist);
                    h += craterShape(d, 0.35f * (0.4f + 0.6f * freshness), 0.12f * freshness) * R * edge;
                    // Few are young enough to be bright still, most of all along the rim.
                    float young = freshness * freshness;
                    young = young * young * freshness;
                    mask = max(mask, (1.0f - smoothstep(1.0f, 2.4f, d)) * mix(0.45f, 1.0f, smoothstep(0.3f, 1.0f, d)) * young * edge);
                }
            }
        }
    }
    return vec2(h, mask);
}

// Distance to the nearest and second nearest feature points (cellular noise).
vec2 cellular(vec3 base, vec3 p, float seed) {
    vec3 fl = floor(p);
    vec3 c0 = base + fl;
    vec3 f = p - fl;
    float d1 = 8.0f, d2 = 8.0f;
    for (int dz = -1; dz <= 1; dz++) {
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                vec3 o = vec3(float(dx), float(dy), float(dz));
                vec3 center = o + hashVec(c0 + o, seed);
                float d = length(f - center);
                if (d < d1) {
                    d2 = d1;
                    d1 = d;
                } else if (d < d2) {
                    d2 = d;
                }
            }
        }
    }
    return vec2(d1, d2);
}
