// Terrain detail functions shared verbatim between the GPU chunk generator and
// the CPU height queries (src/planet/shared.cpp). Same subset rules as snoise.glsl.
//
// Octave k of the planet's noise ladder has wavelength radius / 2^k. The
// includer provides octavePoint(k), the lattice coordinates of the current
// sample point for octave k, computed with enough precision on the CPU.

struct OctPt {
    vec3 base;  // lattice base, integer-valued and reduced mod 289
    vec3 p;
    vec3 up;    // local vertical in this octave's (rotated) lattice frame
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
    // Geology mix of this planet, each 0..1 (regional fields vary them further).
    float hills;     // how far hilliness ranges above the flattest plains
    float plateaus;  // tablelands bounded by escarpments
    float terraces;  // stepped strata (mesas, badlands) in dry regions
    float volcanoes; // density of volcanic cones
    int debugOff;    // debugging: bits switch parts off (1 hills, 2 plateaus, 4 terraces, 8 volcanoes, 16 dunes, 32 craters)
};

// Fractal detail (metres) on top of the macro elevation. rough in 0..1 scales
// the amplitude; mtn in 0..1 blends from rolling hills to sharp ridges.
float detailHeight(PlanetShape P, float rough, float mtn, int kEnd, float texelM, float hillMul) {
    float h = 0.0f;
    // Patches of hills and flats on top of the macro roughness.
    OctPt om = octavePoint(P.kMacro + 1);
    float patchF = clamp(0.35f + 1.3f * (gnoise(om.base, om.p, mod289f(P.seed + 196.0f)) + 0.45f), 0.15f, 1.6f);
    float r = clamp(rough * patchF, 0.0f, 1.0f);
    // Amplitude spectrum: A1 at 1 km wavelength, Hurst exponent H (gnoise ~ +-0.45).
    float relief = P.mountainHeight / 6000.0f;
    float A1 = mix(14.0f, 150.0f, r * r) * relief / 0.45f;
    float H = mix(0.55f, 0.8f, r);
    // Airless ground is blanketed in regolith; its relief is made of craters.
    if (P.type == 7) A1 *= 0.5f;
    vec3 dsum = vec3(0.0f);
    float rel = 1.0f;
    for (int k = P.kMacro; k < kEnd; k++) {
        float lambda = P.radius * exp2(-float(k));
        float amp = A1 * pow(lambda / 1000.0f, H) * min(1.0f, sqrt(20000.0f / lambda));
        // Regional hilliness acts on the hill-sized octaves (not the fine grain)
        // of lowland country; mountains already have their own amplitude.
        amp *= mix(1.0f, hillMul, smoothstep(150.0f, 1500.0f, lambda) * (1.0f - r * r));
        // Loose rock slumps: small bumps are never steeper than about 45 degrees,
        // whatever the gravity makes of the mountains.
        float steepest = 0.4f * lambda;
        amp /= sqrt(1.0f + (amp / steepest) * (amp / steepest));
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

// Octave weight that fades an octave in as the chunk resolution resolves it.
float octFade(PlanetShape P, int k, float texelM) {
    return smoothstep(2.0f, 4.0f, P.radius * exp2(-float(k)) / max(texelM, 1e-3f));
}

// One octave of a region field: (weighted value, squared gradient per metre).
// Octaves finer than minLambda metres are left out. steady 1 returns the typical
// gradient of the octave instead of the local one.
vec2 regionOctave(PlanetShape P, int k, float a, float salt, int kEnd, float texelM, float minLambda, int steady) {
    if (k >= kEnd) return vec2(0.0f);
    float lambda = P.radius * exp2(-float(k));
    a *= octFade(P, k, texelM) * smoothstep(0.7f, 1.8f, lambda / max(minLambda, 1.0f));
    if (a <= 0.0f) return vec2(0.0f);
    OctPt o = octavePoint(k);
    vec4 n = gnoised(o.base, o.p, mod289f(P.seed + salt));
    float gm = a * (steady == 1 ? 0.9f : length(vec3(n.y, n.z, n.w))) / lambda;
    return vec2(a * n.x, gm * gm);
}

// Smooth regional field from octaves k0, k0+1, k0+3, k0+5, k0+7 (largest first):
// returns (value ~ +-0.7, gradient magnitude per metre). The gradient lets
// contour features (escarpments) get a width in metres, independent of how
// fast the field happens to vary there. Only the two broad octaves contribute
// their local gradient: that of the fine ones vanishes at every little bump, and
// dividing by it would throw single points far off the contour, as rock spires.
vec2 regionField(PlanetShape P, int k0, float salt, int kEnd, float texelM, float minLambda) {
    vec2 s = regionOctave(P, k0, 1.0f, salt, kEnd, texelM, 0.0f, 0);
    s += regionOctave(P, k0 + 1, 0.5f, salt + 7.0f, kEnd, texelM, 0.0f, 0);
    s += regionOctave(P, k0 + 3, 0.22f, salt + 14.0f, kEnd, texelM, minLambda, 1);
    s += regionOctave(P, k0 + 5, 0.1f, salt + 21.0f, kEnd, texelM, minLambda, 1);
    s += regionOctave(P, k0 + 7, 0.03f, salt + 28.0f, kEnd, texelM, minLambda, 1);
    return vec2(s.x, sqrt(s.y));
}

// Plain noise value of octave k (about +-0.45).
float regionNoise(PlanetShape P, int k, float salt) {
    OctPt o = octavePoint(k);
    return gnoise(o.base, o.p, mod289f(P.seed + salt));
}

// Multiplier for the amplitude of hills: from near-flat plains to tall hill
// country, varying region by region.
float hillMultiplier(PlanetShape P) {
    int k0 = max(P.kMacro - 1, 2);
    float n = regionNoise(P, k0, 601.0f) + 0.6f * regionNoise(P, k0 + 1, 602.0f) + 0.3f * regionNoise(P, k0 + 2, 603.0f);
    return exp2(clamp(n * 2.0f * (0.4f + P.hills) + (P.hills - 0.45f) * 1.2f, -2.7f, 2.3f));
}

// Escarpment cross-section, u = 0 at the foot, 1 at the top: a talus apron
// rising into a steep face that ends at a sharp rim.
float scarpProfile(float u) {
    return 0.22f * smoothstep(0.0f, 0.55f, u) + 0.78f * smoothstep(0.35f, 0.92f, u);
}

// Tablelands: one or two tiers above the surrounding land, bounded by
// escarpments whose width ranges from sheer cliffs to gentle scarps.
// Returns (height m, steepness mask 0..1, plateau fraction 0..1).
vec3 plateauHeight(PlanetShape P, float landMask, int kEnd, float texelM) {
    if (P.plateaus <= 0.0f || landMask <= 0.0f) return vec3(0.0f);
    int k0 = max(P.kMacro - 1, 2);
    float hn = regionNoise(P, k0, 411.0f);
    float wn = regionNoise(P, k0 + 1, 412.0f);
    float relief = P.mountainHeight / 6000.0f;
    float tierH = mix(70.0f, 650.0f, clamp(0.5f + hn * 1.3f, 0.0f, 1.0f)) * relief;
    float width = mix(25.0f, 900.0f, clamp(0.5f + wn * 1.4f, 0.0f, 1.0f) * clamp(0.5f + wn * 1.4f, 0.0f, 1.0f));
    // Faces average at most ~60 degrees; the profile steepens them near the rim.
    width = max(width, 0.6f * tierH);
    // The rim wanders in bends wider than the face is deep.
    vec2 f = regionField(P, k0, 401.0f, kEnd, texelM, width);
    float t0 = mix(0.42f, 0.02f, P.plateaus);
    float gFloor = 0.6f * exp2(float(k0)) / P.radius;
    // Never sharper than the mesh can show (a cliff narrower than a few cells
    // turns into a comb of alternating top and bottom vertices).
    width = max(width, 6.0f * texelM);
    // Erosion gullies and spurs along the faces: ridged noise from about 450 m
    // across down shifts the rim back and forth, by less than its own size (more
    // would cut the face into needles).
    int kg = int(log2(P.radius / 450.0f) + 0.5f);
    float shift = 0.0f;
    for (int j = 0; j < 3; j++) {
        OctPt og = octavePoint(kg + j);
        float n = gnoise(og.base, og.p, mod289f(P.seed + 438.0f + float(j)));
        float reach = min(width, 0.6f * P.radius * exp2(-float(kg + j)));
        shift += (0.65f - abs(n) * 2.2f) * (j == 0 ? 0.5f : j == 1 ? 0.33f : 0.17f) * reach * octFade(P, kg + j, texelM);
    }
    float h = 0.0f, steep = 0.0f, frac = 0.0f;
    for (int i = 0; i < 2; i++) {
        // Metres from the rim line. Floor the gradient: near the field's extrema it
        // vanishes and the distance estimate would turn the scarp into a wall.
        float d = (f.x - (t0 + float(i) * 0.16f)) / max(f.y, gFloor);
        // Gullies only shift the rim itself: farther out, a strong ridge of the
        // noise would stand up from the plain as a lone spire.
        d += 1.1f * shift * (1.0f - smoothstep(0.5f, 1.05f, abs(d) / width));
        float u = clamp(d / width + 0.5f, 0.0f, 1.0f);
        h += tierH * (i == 0 ? 1.0f : 0.7f) * scarpProfile(u);
        steep = max(steep, 4.0f * u * (1.0f - u) * (1.0f - smoothstep(60.0f, 400.0f, width)));
        if (i == 0) frac = u;
    }
    return vec3(h * landMask, steep * landMask, frac * landMask);
}

// Stepped strata: benches separated by steep risers, on absolute height so
// the layers stay horizontal. amount 0..1.
float terraced(float h, float stepH, float amount) {
    float x = h / stepH;
    float fl = floor(x);
    float f = x - fl;
    // Risers span most of a step: steep enough to read as benches, wide enough
    // for the mesh on steeper ground.
    float t = smoothstep(0.12f, 0.88f, f);
    return (fl + mix(f, t, amount * 0.85f)) * stepH;
}

// Volcanic cones on a lattice of cells about radius/2^kMacro across:
// stratovolcanoes (steep, concave) and shields (broad, low), with summit
// craters. Returns (height m, cone mask 0..1).
vec2 volcanoHeight(PlanetShape P, float rough, int kEnd, float texelM) {
    if (P.volcanoes <= 0.0f) return vec2(0.0f);
    int kv = max(P.kMacro, 3);
    float cellM = P.radius * exp2(-float(kv));
    // Presence must depend on the cell alone: a threshold on anything that varies
    // across the cone (like roughness) slices volcanoes in half.
    float density = P.volcanoes;
    OctPt o = octavePoint(kv);
    vec3 fl = floor(o.p);
    vec3 c0 = o.base + fl;
    vec3 f = o.p - fl;
    float h = 0.0f, mask = 0.0f;
    float relief = P.mountainHeight / 6000.0f;
    for (int dz = -1; dz <= 1; dz++) {
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                vec3 off = vec3(float(dx), float(dy), float(dz));
                vec3 c = c0 + off;
                vec3 hv = hashVec(c, mod289f(P.seed + 501.0f));
                if (hv.x > density) continue;
                vec3 j = hashVec(c, mod289f(P.seed + 502.0f));
                vec3 center = off + 0.2f + 0.6f * j;
                bool shield = hv.z < 0.35f;
                float R = shield ? 0.3f + 0.25f * hv.y : 0.12f + 0.18f * hv.y;
                // Horizontal distance to the vent: the feature point projected onto
                // the surface, so the planet never slices a cone off-centre.
                vec3 dv = f - center;
                float vz = dot(dv, o.up);
                // Only vents near the surface: one far above or below would pop in
                // and out as the sample crosses lattice cells. (Over a cone's
                // footprint vz barely changes, so each cone is all there or not.)
                float near = 1.0f - smoothstep(0.4f, 0.5f, abs(vz));
                if (near <= 0.0f) continue;
                float d = length(dv - o.up * vz) / R;
                if (d >= 1.0f) continue;
                float Hm = R * cellM * (shield ? 0.07f : 0.3f) * (0.7f + 0.6f * fract(hv.y * 7.31f));
                Hm = min(Hm, (shield ? 12000.0f : 6500.0f) * max(relief, 0.6f));
                float cone = shield ? (1.0f - d * d) * (1.0f - 0.3f * d) : pow(1.0f - d, 1.7f);
                float caldera = shield ? 0.16f : 0.09f;
                float crater = (1.0f - smoothstep(caldera * 0.55f, caldera, d)) * Hm * (shield ? 0.06f : 0.18f);
                // Small cones are only resolved once the chunk is fine enough.
                float res = smoothstep(2.0f, 6.0f, R * cellM / max(texelM, 1e-3f));
                h += (Hm * cone - crater) * res * near;
                mask = max(mask, (1.0f - d) * res * near);
            }
        }
    }
    return vec2(h, mask);
}

// First octave of craters drawn with the detail. The macro map blurs any crater
// smaller than a few of its cells, so on worlds without rivers (whose courses
// need all large relief in the map) the last few octaves of it are left out there.
int craterStart(PlanetShape P) { return P.type == 6 || P.type == 7 ? max(P.kMacro - 3, 3) : P.kMacro; }

// Impact craters from octave kStart to kEnd: returns (height metres, mask).
vec2 craterHeight(PlanetShape P, int kStart, int kEnd, float texelM) {
    float h = 0.0f;
    float mask = 0.0f;
    if (P.craterDensity <= 0.0f || (P.debugOff & 32) != 0) return vec2(0.0f, 0.0f);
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
        mask = max(mask, c.y * (k > 9 ? 0.6f : 1.0f) * fade);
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

// Sinkholes (dolines) pitting limestone country; karst 0..1 scales their depth
// (presence depends on the lattice cell alone, so none is ever cut in half).
float dolineHeight(PlanetShape P, float karst, float texelM) {
    if (karst <= 0.01f) return 0.0f;
    int k = int(log2(P.radius / 350.0f));
    float cellM = P.radius * exp2(-float(k));
    float res = smoothstep(2.0f, 6.0f, 0.2f * cellM / max(texelM, 1e-3f));
    if (res <= 0.0f) return 0.0f;
    OctPt o = octavePoint(k);
    vec3 fl = floor(o.p);
    vec3 c0 = o.base + fl;
    vec3 f = o.p - fl;
    float h = 0.0f;
    for (int dz = -1; dz <= 1; dz++) {
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                vec3 off = vec3(float(dx), float(dy), float(dz));
                vec3 c = c0 + off;
                vec3 hv = hashVec(c, mod289f(P.seed + 811.0f));
                if (hv.x > 0.55f) continue;
                vec3 j = hashVec(c, mod289f(P.seed + 812.0f));
                vec3 dv = f - (off + 0.15f + 0.7f * j);
                float vz = dot(dv, o.up);
                float near = 1.0f - smoothstep(0.4f, 0.5f, abs(vz));
                if (near <= 0.0f) continue;
                float R = 0.12f + 0.22f * hv.y; // radius in cells
                float d = length(dv - o.up * vz) / R;
                if (d >= 1.0f) continue;
                float bowl = 1.0f - d * d;
                h -= R * cellM * (0.25f + 0.2f * hv.z) * bowl * bowl * near;
            }
        }
    }
    return h * karst * res;
}

// Keeps the relief h (m, on the macro elevation elev) from flooding land, or making new land
// in the sea. Smooth: unchanged above lo + k, easing onto lo below it. Off the coast lo
// sinks away quickly, but not at once: the shore would be a cliff wherever a hollow meets
// the line where the macro elevation is zero.
float aboveSea(float h, float elev) {
    float lo = elev > 0.0f ? -0.7f * elev : 9.0f * elev, k = 15.0f;
    float d = h - lo;
    return lo + (d > k ? d : k * exp(d / k - 1.0f));
}

// Everything added to the macro elevation except rivers and craters: hills,
// tablelands, strata, volcanoes, dunes and sinkholes. elev is the macro
// elevation (m), moist 0..1, sand 0..1, panFlat 0..1 levels salt pans, karst 0..1,
// valley from riverValley, riverland 0..1 the country (tens of km) along rivers.
// Returns (height offset m, steep-rock mask, volcanic mask, plateau fraction).
vec4 surfaceRelief(PlanetShape P, float elev, float rough, float moist, float sand, int kEnd, float texelM, vec2 valley,
                   float panFlat, float karst, float riverland) {
    float mtn = clamp(rough * 1.2f - 0.1f, 0.0f, 1.0f);
    float hm = (P.debugOff & 1) != 0 ? 1.0f : hillMultiplier(P);
    float d0 = detailHeight(P, rough, mtn, kEnd, texelM, hm);
    // Rivers have long filled the hollows on their way: broad ones over tens of
    // kilometres, or the river would run through them on a rampart of its own. Hills
    // are only cleared close to the channel (gorges through high ground stay).
    float up = 0.5f * (d0 + sqrt(d0 * d0 + 100.0f));
    float h = up * (1.0f - 0.3f * riverland) * (1.0f - 0.85f * valley.x) + (d0 - up) * (1.0f - 0.92f * riverland) * (1.0f - 0.85f * valley.y);
    float wild = up * (1.0f - 0.3f * riverland) + (d0 - up) * (1.0f - 0.92f * riverland); // (without the valley)
    // Tablelands only on land, away from the sea floor.
    bool liquidWorld = P.type == 3 || P.type == 4 || P.type == 11;
    float landMask = liquidWorld ? smoothstep(-30.0f, 120.0f, elev) : 1.0f;
    vec3 pl = (P.debugOff & 2) != 0 ? vec3(0.0f) : plateauHeight(P, landMask, kEnd, texelM);
    h += pl.x * (1.0f - 0.6f * valley.x);
    wild += pl.x;
    // Strata in dry country.
    float arid = 1.0f - moist;
    float tAmt = P.terraces * smoothstep(0.45f, 0.8f, arid) * clamp(0.5f + regionNoise(P, max(P.kMacro - 1, 2), 421.0f) * 1.6f, 0.0f, 1.0f);
    tAmt *= 1.0f - smoothstep(0.25f, 0.5f, rough); // badlands and mesas, not mountain flanks
    if ((P.debugOff & 4) != 0) tAmt = 0.0f;
    if (tAmt > 0.0f) {
        float stepH = mix(12.0f, 45.0f, clamp(0.5f + regionNoise(P, max(P.kMacro, 2), 422.0f) * 1.5f, 0.0f, 1.0f));
        float fade = 1.0f - smoothstep(stepH * 0.5f, stepH * 2.0f, texelM); // only where the mesh resolves the steps
        h = terraced(elev + h, stepH, tAmt * fade) - elev;
    }
    vec2 v = (P.debugOff & 8) != 0 ? vec2(0.0f) : volcanoHeight(P, rough, kEnd, texelM);
    h += v.x * (1.0f - valley.x);
    if ((P.type == 5 || P.type == 11) && (P.debugOff & 16) == 0) h += duneHeight(P, P.kMacro, kEnd, sand) * (1.0f - valley.x);
    h += dolineHeight(P, karst, texelM) * (1.0f - valley.x);
    // Salt pans are the flattest ground there is.
    h *= 1.0f - panFlat;
    // On worlds with seas, keep land above water: hollows may dip to 30% of the
    // macro elevation, so the coastlines and drainage of the macro map hold.
    if (liquidWorld && elev > -300.0f) {
        h = aboveSea(h, elev);
        // Where low hills stand on ground below the sea, clearing them from a valley would
        // let the sea in: a moat round every delta. The land stays, low and flat.
        if (valley.x + valley.y > 0.0f) h = max(h, min(elev + aboveSea(wild, elev), 4.0f) - elev);
    }
    return vec4(h, max(pl.y, tAmt * 0.5f), v.y, pl.z);
}

// ---- Lakes. The macro map knows them only by its cells (some 30 km): mask is their share
// around a point, level the water level of the lake nearest to it. The shore is where the
// ground rises through that level; where it does not by itself, it is raised to, gently,
// as the mask runs out (else the water would end in a wall). Returns (height, water level).
vec2 lakeShore(PlanetShape P, float h, float water, float mask, float level) {
    if (mask <= 0.0f || level < -1e5f) return vec2(h, water);
    // Bays and headlands: the mask alone would draw every lake as a smooth oval.
    int k = int(log2(P.radius / 24000.0f));
    OctPt o0 = octavePoint(k);
    OctPt o1 = octavePoint(k + 1);
    OctPt o2 = octavePoint(k + 3);
    OctPt o3 = octavePoint(k + 5);
    float ragged = 0.26f * gnoise(o0.base, o0.p, mod289f(P.seed + 751.0f)) + 0.17f * gnoise(o1.base, o1.p, mod289f(P.seed + 752.0f)) +
                   0.09f * gnoise(o2.base, o2.p, mod289f(P.seed + 753.0f)) + 0.04f * gnoise(o3.base, o3.p, mod289f(P.seed + 754.0f));
    mask = max(mask + ragged * smoothstep(0.02f, 0.2f, mask) * (1.0f - smoothstep(0.4f, 0.6f, mask)), 0.001f);
    float lowest;
    if (mask > 0.5f) lowest = level - 60.0f - 2000.0f * (mask - 0.5f);
    else {
        float out01 = 1.0f - smoothstep(0.0f, 0.22f, mask);
        lowest = level + mix(4.0f, -60.0f, smoothstep(0.3f, 0.5f, mask)) - 900.0f * out01 * out01 / max(1.02f - out01, 0.02f);
    }
    // No hills in the middle of it: rivers find water there.
    float highest = level + mix(90.0f, -5.0f, smoothstep(0.18f, 0.42f, mask)) + 4000.0f * max(0.18f - mask, 0.0f) / max(mask, 0.004f);
    float up = highest - h;
    h = highest - 0.5f * (0.93f * up + 1.07f * sqrt(up * up + 60.0f));
    // (Soft limits: no crease along the shore; and beyond them a little of the relief
    // is left, turned over, so that the land is not ironed flat.)
    float d = h - lowest;
    h = lowest + 0.5f * (0.93f * d + 1.07f * sqrt(d * d + 60.0f));
    return vec2(h, mask > 0.24f ? max(water, level) : water);
}

// ---- Rivers (segments from PlanetMacro::chunkRivers, offsets from a reference
// direction; q is the sample's offset from that same reference).

// a: nearest channel: distance to its edge, to its centre line (m), width, water
//    level. b: nearest channel: distance along the river in channel widths,
//    signed offset from its centre line (m), its band (m), its kind (RiverKind).
// c: over all channels: delta or wetland plain height (m), how fully the plain
//    replaces the ground, wetland, depth of a sinkhole (m).
// d: over all channels: x: how far a delta builds out under water (weight);
//    y: how much the relief is subdued around delta and wetland plains.
struct RiverHit {
    vec4 a;
    vec4 b;
    vec4 c;
    vec4 d;
};

RiverHit riverStart() {
    RiverHit r;
    r.a = vec4(1e30f, 1e30f, 0.0f, 0.0f);
    r.b = vec4(0.0f);
    r.c = vec4(-1e30f, 0.0f, 0.0f, 0.0f);
    r.d = vec4(0.0f);
    return r;
}

// Shoreline wobble of delta plains and wetlands (multiplies their bands).
float riverBandScale(PlanetShape P) {
    OctPt o = octavePoint(int(log2(P.radius / 3000.0f)));
    OctPt o2 = octavePoint(int(log2(P.radius / 700.0f)));
    return 0.85f + 0.5f * gnoise(o.base, o.p, mod289f(P.seed + 741.0f)) + 0.3f * gnoise(o2.base, o2.p, mod289f(P.seed + 743.0f));
}

// Pools and lagoons on delta plains and in marshes (0..1), faded out where the
// chunk cannot resolve them.
float pondMask(PlanetShape P, float texelM) {
    int k = int(log2(P.radius / 400.0f));
    OctPt o = octavePoint(k);
    OctPt o2 = octavePoint(k + 2);
    float n = gnoise(o.base, o.p, mod289f(P.seed + 731.0f)) + 0.5f * gnoise(o2.base, o2.p, mod289f(P.seed + 733.0f));
    return smoothstep(0.12f, 0.35f, n) * smoothstep(2.0f, 4.0f, P.radius * exp2(-float(k)) / max(texelM, 1e-3f));
}

// q: the sample's offset from the segments' reference direction; up: the
// sample's own direction. E: bands at the ends (m), kind, sinkhole radius at B.
RiverHit riverNearest(RiverHit best, vec3 q, vec3 up, vec4 A, vec4 B, vec4 L, vec4 E, float radius, float bandScale) {
    vec3 a = vec3(A);
    vec3 sg = vec3(B) - a;
    float t = clamp(dot(q - a, sg) / max(dot(sg, sg), 1e-30f), 0.0f, 1.0f);
    vec3 dv = q - (a + sg * t);
    float d = length(dv) * radius;
    float w = mix(A.w, B.w, t);
    float n = d - w * 0.5f;
    float lev = mix(L.x, L.y, t);
    float band = mix(E.x, E.y, t) * bandScale;
    if (band > 1.0f) {
        // The plain a delta distributary builds (levees highest by the channel,
        // then a gentle submerged front), or the flat a wetland channel floods.
        // Combined with max over all channels, so it stays continuous where one
        // channel takes over from the next. The front fades out within 1.5 km
        // past the band; beyond 2 km the plain plunges out of the way (chunks
        // collect channels about that far).
        float x = d / band;
        float beyond = max(d - band, 0.0f);
        float far = max(beyond - 2000.0f, 0.0f);
        bool wetland = E.z > 1.5f;
        float plain = wetland ? lev + 0.4f - 0.05f * beyond : lev + 1.4f - min(x, 1.0f) - 0.012f * beyond;
        plain -= 0.05f * far * far;
        float wgt = 1.0f - smoothstep(1.0f, 1.5f, x);
        best.c.x = max(best.c.x, plain);
        best.c.y = max(best.c.y, wgt);
        // (Ramped in with the band, so a drowned valley above the delta narrows
        // into it gradually.)
        if (!wetland) best.d.x = max(best.d.x, (1.0f - smoothstep(band, band + 1500.0f, d)) * smoothstep(0.0f, 600.0f, band));
        // Hills return gradually beyond the plain (however narrow its band).
        best.d.y = max(best.d.y, 1.0f - smoothstep(band, band * 1.5f + 300.0f, d));
        // Marsh on the plain (not along the river arriving at it).
        best.c.z = max(best.c.z, wgt * (wetland ? 1.0f : (E.z > 0.5f ? 0.5f : 0.0f)));
    }
    if (E.w > 0.0f) {
        // The sinkhole a karst river vanishes into.
        float de = length(q - vec3(B)) * radius / E.w;
        float bowl = max(1.0f - de * de, 0.0f);
        best.c.w = max(best.c.w, E.w * 0.2f * bowl * bowl);
    }
    if (n < best.a.x) {
        float side = dot(cross(sg, dv), up) >= 0.0f ? 1.0f : -1.0f;
        best.a = vec4(n, d, w, lev);
        best.b = vec4(mix(L.z, L.w, t), side * d, band, E.z);
    }
    return best;
}

// How much a river valley (or a delta plain) suppresses the relief around it (0..1):
// x: hills, y: hollows (over a wider strip: their filling must not end in a slope).
vec2 riverValley(RiverHit hit) {
    vec4 best = hit.a;
    if (best.z <= 0.0f) return vec2(hit.d.y, hit.d.y);
    float halfW = best.z * 0.5f;
    return vec2(max(hit.d.y, 1.0f - smoothstep(halfW, halfW + max(best.z * 4.0f, 400.0f), best.y)),
                max(hit.d.y, 1.0f - smoothstep(halfW, halfW + max(best.z * 4.0f, 1200.0f), best.y)));
}

// Carve the channel: banks only ever lower the ground towards the water, and
// cut steeper canyon walls through tablelands. Delta plains and wetlands level
// the ground around their channels. pond: pondMask; texelM: the chunk's texel
// size. Returns (height, water level, wetness, surface class: + pale sediment
// or salt, - marsh).
vec4 riverCarve(float h, float water, float macroElev, RiverHit hit, float plateauFrac, bool liquid, float pond, float texelM) {
    vec4 best = hit.a;
    float wet = 0.0f, cls = 0.0f;
    if (hit.c.x > -1e4f) {
        // Levelled to the plain near the channels, but not up hillsides: only
        // on low ground near the plain's level. Under water the delta front
        // builds out (only there, or it would raise dry hollows).
        float keep = 1.0f - smoothstep(25.0f, 120.0f, macroElev - hit.c.x);
        float under = 1.0f - smoothstep(water - 3.0f, water + 3.0f, h);
        h = mix(h, max(h, hit.c.x), hit.d.x * under);
        // Levels low rises onto the plain, but leaves the hills around it alone
        // (no trough with walls along the band's edge).
        float wf = hit.c.y * keep * (1.0f - smoothstep(4.0f, 25.0f, h - hit.c.x));
        if (hit.c.x > h) wf *= under;
        h = mix(h, hit.c.x, wf);
        float marshW = hit.c.z * keep;
        if (marshW > 0.0f) {
            float dip = 2.2f * pond * marshW;
            h -= dip;
            // (Never above the channel next to it: they are joined.)
            if (liquid && dip > 0.95f) water = max(water, best.w > -1e5f ? min(hit.c.x - 0.9f, best.w) : hit.c.x - 0.9f);
            cls = -marshW;
            wet = marshW;
        }
    }
    h -= hit.c.w; // sinkhole
    if (best.z > 0.0f) {
        // Channels narrower than the mesh can resolve are drawn ~1.5 texels wide
        // (rather than as a dotted line), and shallower to match.
        // Those far too narrow for it have no water here, but keep their valley: left
        // out, a gorge would end in a cliff where a finer chunk carries it on.
        float trueHalfW = best.z * 0.5f;
        bool thin = best.z < 0.35f * texelM;
        float halfW = thin ? trueHalfW : max(trueHalfW, 0.75f * texelM);
        // Dry washes and karst valleys (kinds 3, 4) keep the river's levels but
        // carry no water; on worlds without liquid every channel is dry.
        bool dryKind = hit.b.w > 2.5f;
        bool flowing = best.w > -1e5f && !dryKind && !thin;
        float level0 = best.w > -1e5f ? best.w : macroElev - 3.0f;
        float level = level0 - hit.c.w; // the channel (and its water) pours down into a sinkhole
        float depth = thin ? 0.0f : (1.5f + best.z * 0.035f) * trueHalfW / halfW * (dryKind ? 0.5f : 1.0f);
        // Capped so it stays within the reach that chunks collect segments for.
        float bank = min(halfW * 2.0f + max(h - level, 0.0f) * mix(6.0f, 1.4f, plateauFrac) + 60.0f, 1500.0f);
        // Levels are fitted to the ground (PlanetMacro: fitRiverLevels); where a little of
        // it still lies lower, the banks slope down to it instead of ending in a wall.
        if (flowing && liquid && best.y >= halfW && h < level) {
            float x = best.y - halfW;
            h = mix(h, max(h, level + 0.3f - 0.05f * x - 1e-4f * x * x), smoothstep(water - 1.0f, water + 0.5f, h));
        }
        if (best.y < halfW + bank) {
            float tt = smoothstep(halfW, halfW + bank, best.y);
            wet = max(wet, 1.0f - tt);
            if (dryKind && hit.b.w < 3.5f) cls = max(cls, 0.35f * (1.0f - smoothstep(halfW, halfW * 1.6f + 20.0f, best.y))); // pale gravel bed
            if (best.y < halfW) {
                float r = best.y / halfW;
                h = min(h, level - depth * max(1.0f - r * r, 0.0f) - 0.3f);
                if (flowing && liquid) water = max(water, level);
                // Islands: lens-shaped, a few channel widths long, near mid-channel,
                // coming and going along the river (wide rivers have more).
                float w = best.z;
                if (w > 50.0f && trueHalfW >= halfW) {
                    // hit.b.x counts channel widths along the river (see RiverSeg::u0).
                    vec3 ia = mod(vec3(hit.b.x / 3.5f, 1.3f, 3.7f), 289.0f);
                    vec3 fa = floor(ia);
                    float bump = smoothstep(mix(0.12f, 0.0f, smoothstep(80.0f, 600.0f, w)), 0.3f, gnoise(fa, ia - fa, 211.0f));
                    if (bump > 0.0f) {
                        vec3 ic = mod(vec3(hit.b.x / 6.0f, 5.9f, 1.1f), 289.0f);
                        vec3 fc = floor(ic);
                        float centre = halfW * 0.4f * gnoise(fc, ic - fc, 97.0f);
                        // Lens shape: tapered ends, and no slivers too thin to read as land.
                        float halfIsl = halfW * 0.6f * smoothstep(0.15f, 0.7f, bump);
                        float e = abs(hit.b.y - centre) / max(halfIsl, 1e-3f); // 0 at the island's spine
                        float isl = (1.0f - smoothstep(0.55f, 1.0f, e)) * smoothstep(6.0f, 14.0f, halfIsl);
                        if (isl > 0.0f) h = mix(h, level + 0.6f + 2.2f * bump, isl);
                    }
                }
            } else if (h > level + 0.4f) {
                h = mix(level + 0.4f, h, tt);
            }
        }
    }
    return vec4(h, water, wet, cls);
}
