// Terrain detail functions shared verbatim between the GPU chunk generator and
// the CPU height queries (src/planet/shared.cpp). Same subset rules as snoise.glsl.
//
// Octave k of the planet's noise ladder has wavelength radius / 2^k. The
// includer provides octavePoint(k), the lattice coordinates of the current
// sample point for octave k, computed with enough precision on the CPU.

struct OctPt {
    vec3 base;  // lattice base, integer-valued and reduced mod 289
    vec3 p;
};

OctPt octavePoint(int k);

struct PlanetShape {
    float radius;
    float mountainHeight;
    float craterDensity;
    float volcanism;
    float seed;   // integer-valued, in [0, 289)
    int type;     // BodyType
    int kMacro;   // first octave not contained in the macro map
};

// Fractal detail (metres) on top of the macro elevation. rough in 0..1 scales
// the amplitude; mtn in 0..1 blends from rolling hills to sharp ridges.
float detailHeight(PlanetShape P, float rough, float mtn, int kEnd, float texelM) {
    float h = 0.0f;
    // Patches of hills and flats on top of the macro roughness.
    OctPt om = octavePoint(P.kMacro + 1);
    float patchF = clamp(0.35f + 1.3f * (gnoise(om.base, om.p, mod289f(P.seed + 196.0f)) + 0.45f), 0.15f, 1.6f);
    float r = clamp(rough * patchF, 0.0f, 1.0f);
    // Amplitude spectrum: A1 at 1 km wavelength, Hurst exponent H (gnoise ~ +-0.45).
    float relief = P.mountainHeight / 6000.0f;
    float A1 = mix(14.0f, 150.0f, r * r) * relief / 0.45f;
    float H = mix(0.55f, 0.8f, r);
    vec3 dsum = vec3(0.0f);
    float rel = 1.0f;
    for (int k = P.kMacro; k < kEnd; k++) {
        float lambda = P.radius * exp2(-float(k));
        float amp = A1 * pow(lambda / 1000.0f, H) * min(1.0f, sqrt(20000.0f / lambda));
        // Fade octaves in as they become resolvable, so LOD levels blend instead of popping.
        amp *= smoothstep(2.0f, 4.0f, lambda / max(texelM, 1e-3f));
        OctPt o = octavePoint(k);
        vec4 n = gnoised(o.base, o.p, mod289f(P.seed + float(k) * 17.0f));
        float ridge = 1.0f - abs(n.x) * 1.8f;
        ridge = ridge * abs(ridge) - 0.3f;
        float v = mix(n.x, ridge * 0.6f, mtn);
        // Derivative damping gives eroded-looking slopes and smooth valleys.
        dsum += vec3(n.y, n.z, n.w) * rel;
        float damp = 1.0f / (1.0f + dot(dsum, dsum) * 0.2f);
        h += amp * v * mix(1.0f, damp, 0.3f + 0.5f * mtn);
        rel *= 0.6f;
    }
    return h;
}

// Impact craters from octave kStart to kEnd: returns (height metres, mask).
vec2 craterHeight(PlanetShape P, int kStart, int kEnd, float texelM) {
    float h = 0.0f;
    float mask = 0.0f;
    if (P.craterDensity <= 0.0f) return vec2(0.0f, 0.0f);
    int k0 = max(kStart, 3);
    for (int k = k0; k < kEnd; k++) {
        OctPt o = octavePoint(k);
        float dens = P.craterDensity * (k < 7 ? 0.22f : 0.38f);
        vec2 c = craterLayer(o.base, o.p, mod289f(P.seed + 133.0f + float(k) * 13.0f), dens);
        float cell = P.radius * exp2(-float(k));
        float fade = smoothstep(1.5f, 3.0f, cell / max(texelM, 1e-3f));
        // Large basins are relatively shallower than small fresh craters.
        float depthScale = mix(0.25f, 1.0f, clamp(float(k - 3) / 10.0f, 0.0f, 1.0f));
        h += c.x * cell * depthScale * fade;
        mask = max(mask, c.y * (k > 9 ? 1.0f : 0.6f) * fade);
    }
    return vec2(h, mask);
}

// Dunes for sandy worlds: long ridged waves with a dominant direction.
float duneHeight(PlanetShape P, int kStart, int kEnd, float sandiness) {
    if (sandiness <= 0.0f) return 0.0f;
    float h = 0.0f;
    int k0 = max(kStart, 13);
    for (int k = k0; k < min(kEnd, 18); k++) {
        OctPt o = octavePoint(k);
        OctPt ow = octavePoint(k - 2);
        float w = gnoise(ow.base, ow.p, mod289f(P.seed + 44.0f)) * 1.5f;
        // Only integer combinations of the lattice base keep chunks seamless.
        float s = o.base.x + o.p.x + o.base.y + o.p.y + w;
        float f = s - floor(s);
        float ridge = 1.0f - abs(f * 2.0f - 1.0f);
        h += ridge * ridge * P.radius * exp2(-float(k)) * 0.06f;
    }
    return h * sandiness;
}
