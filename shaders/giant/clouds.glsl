// The clouds of gas and ice giants as seen from above: what colour they are at a place, and what goes on
// there. Shared by the globe (system/giant.frag) and by the maps of the clouds close by (giant/*.comp).
// Needs PI.
#ifndef GIANT_CLOUDS_GLSL
#define GIANT_CLOUDS_GLSL

uniform sampler3D uNoise3D;
uniform sampler3D uSlope3D; // its slope, see Renderer::slope3D()
uniform vec3 uBand[4];
uniform float uBandCount;
uniform float uTurb;
uniform float uSeed;
uniform float uPhase0, uPhase1;  // flow-map phases (s) of the two blended band patterns
uniform float uEpoch0, uEpoch1;  // their epochs (fresh eddies each epoch)
uniform float uPhaseW;           // weight of the first
// What lives in the clouds, see system/giant_weather.h.
uniform vec4 uVortexA[14];       // centre (body frame), radius (rad)
uniform vec4 uVortexB[14];       // strength, how red or dark, how much longer than high, how far turned (rad)
uniform int uVortices;
uniform vec4 uPlumeA[5];         // convective outbreaks: latitude, longitude of the head, length of the wake, width (rad)
uniform vec2 uPlumeB[5];         // strength, how fresh
uniform vec4 uCyclone[18];       // round the poles, 9 each: place (rad from the pole), size (rad), how far turned
uniform int uCyclones[2];
uniform int uHexagon[2];
uniform float uHexTurn[2], uMurkTurn;
uniform float uYears;            // clock of the belts' colours
uniform float uDays;             // clock of all that churns
uniform float uIce0, uIce1, uIceEpoch0, uIceEpoch1, uIceW; // like the phases above, for the short-lived ice clouds of ice giants
uniform float uSunZ;             // sine of the latitude the sun stands over
uniform int uIceGiant;

float gPx = 0.0; // size of a pixel on the globe (rad): finer things are left out

// Noise of cells of size 1, -1..1; px: the size of a pixel in it.
float tn(vec3 p, float px) { return textureLod(uNoise3D, p * 0.0625, log2(max(px * 8.0, 1e-3))).r * 2.0 - 1.0; }
float tfbm(vec3 p, float px) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 5 && px < 1.0; i++) {
        s += a * tn(p, px);
        p = p * 2.1 + 3.7;
        px *= 2.1;
        a *= 0.5;
    }
    return s;
}

vec3 bandColor(float x) {
    x = fract(x) * 4.0;
    int i = int(x);
    float f = smoothstep(0.0, 1.0, fract(x));
    vec3 a = uBand[i & 3], b = uBand[(i + 1) & 3];
    return mix(a, b, f);
}

float jetAt(float lat) { return sin(lat * uBandCount * 0.5) * 0.6 + 0.4 * sin(lat * 3.1); }
vec3 spinZ(vec3 d, float a) { return vec3(cos(a) * d.x - sin(a) * d.y, sin(a) * d.x + cos(a) * d.y, d.z); }
vec3 turnAbout(vec3 p, vec3 k, float a) { return p * cos(a) + cross(k, p) * sin(a) + k * dot(k, p) * (1.0 - cos(a)); }

// Eddies: the flow round the hills and hollows of a noise with `many` cells to a radian carries what is
// there along. Lines drawn across it roll up into curls.
vec3 eddies(vec3 d, float many, float strength, float slide) {
    float px = gPx * many;
    if (px > 0.8) return d;
    vec3 g = (textureLod(uSlope3D, (d * many + vec3(uSeed * 3.1, slide, uSeed)) * 0.0625, log2(max(px, 0.2) * 12.0)).rgb - 0.5) * 5.4;
    return normalize(d + cross(d, g) * (strength / many));
}

// The banded pattern after phaseT seconds of zonal shear from a fresh state.
vec3 bandAlbedo(vec3 d, float phaseT, float epoch) {
    float lat = asin(clamp(d.z, -1.0, 1.0));
    // Alternating zonal jets: rotate longitude by a latitude-dependent angle.
    vec3 q = spinZ(d, phaseT * 4e-6 * jetAt(lat));
    // Where the jets rub against each other, and in the restless belts, they roll up into eddies upon
    // eddies; the calm zones hardly stir. (All of it goes on changing: the eddies move through their
    // pattern, too.)
    float roll = phaseT * 2.4e-6 + epoch * 1.71;
    float restless = uTurb * (0.35 + 0.9 * smoothstep(-0.25, 0.5, tn(vec3(lat * 7.0, uSeed + 9.0, uYears * 0.3), 0.0)));
    vec3 e = eddies(q, 5.0, 0.17 * restless, roll);
    e = eddies(e, 13.0, 0.42 * restless, roll * 1.7);
    e = eddies(e, 31.0, 0.42 * restless, roll * 2.3);
    e = eddies(e, 83.0, 0.3 * restless, roll * 3.1);
    float latw = asin(clamp(e.z, -1.0, 1.0));
    // Belts change colour over the years, fade under white cloud, and come back.
    float b = sin(latw) * uBandCount * 0.25 + 0.25 * tfbm(vec3(latw * 8.0, uSeed, 1.0), gPx * 8.0) + 0.09 * tn(vec3(latw * 5.0, uSeed + 3.0, uYears * 0.22), 0.0);
    vec3 col = bandColor(b);
    // Belts (dark) and zones (bright) alternate with latitude.
    float zone = 0.5 + 0.5 * sin(latw * uBandCount * 1.7 + uSeed * 3.0);
    float faded = smoothstep(0.15, 0.6, tn(vec3(lat * 4.0 + 11.0, uSeed, uYears * 0.35), 0.0));
    // Filaments: drawn out along the bands, and wound up with the eddies.
    float fil = tfbm(vec3(e.xy * 5.0, e.z * 46.0) + vec3(uSeed, 0.0, roll), gPx * 90.0), fine = tfbm(vec3(e.xy * 22.0, e.z * 130.0) + vec3(uSeed + 5.0, 0.0, roll * 2.0), gPx * 300.0);
    col *= mix(mix(0.7, 1.0, faded), 1.12, smoothstep(0.25, 0.75, zone + 0.35 * fil));
    col *= 1.0 + (0.34 * fil + 0.3 * fine) * (0.5 + 0.6 * restless);
    // Little white clouds in torn flocks, a few days each.
    float flock = tn(e * 6.0 + vec3(uSeed, epoch * 5.3, phaseT * 5e-6), gPx * 6.0) * 0.5 + 0.5;
    return mix(col, vec3(0.95), smoothstep(0.55, 1.0, smoothstep(0.62, 0.9, flock) * 0.75 + 0.9 * fine) * 0.45);
}

// How freshly it boils up at a place: 0..1 (lightning goes with it).
float gFresh = 0.0;
float gFreshAt = 9.0; // how far off the nearest of that begins (rad)
float gWake = 0.0, gOval = 0.0; // the same for the wake of an outbreak, and the inside of a great oval

// Convective outbreaks: white heads, and wakes torn up by the shear.
vec3 outbreaks(vec3 col, vec3 d) {
    float lat = asin(clamp(d.z, -1.0, 1.0)), lon = atan(d.y, d.x);
    gFresh = gWake = 0.0;
    gFreshAt = 9.0;
    for (int i = 0; i < 5; i++) {
        float strength = uPlumeB[i].x, width = uPlumeA[i].w;
        if (strength <= 0.0) continue;
        if (uPlumeB[i].y > 0.0) gFreshAt = min(gFreshAt, max(distance(d, vec3(cos(uPlumeA[i].x) * vec2(cos(uPlumeA[i].y), sin(uPlumeA[i].y)), sin(uPlumeA[i].x))) - width * 4.0, 0.0));
        if (abs(lat - uPlumeA[i].x) > width * 3.5) continue;
        float way = sign(uPlumeA[i].z), len = abs(uPlumeA[i].z), x = mod((lon - uPlumeA[i].y) * way, 2.0 * PI);
        float ahead = x > PI ? x - 2.0 * PI : x; // (negative: before the head)
        // Turbulence of its own size, drawn out along the wake, that never stands still.
        vec3 q = spinZ(d, -uPlumeA[i].y);
        q = vec3(q.xy * 0.55, q.z) * (1.1 / max(width, 0.01)) + vec3(uSeed, float(i) * 7.0, uDays * 0.9);
        float n = tfbm(q, gPx * 1.1 / max(width, 0.01)) * 2.0, n2 = tfbm(q * 3.1 + 5.0, gPx * 3.4 / max(width, 0.01)) * 2.0;
        // (Waves in the wake: its edges roll up into curls.)
        float along = x / len, y = (lat - uPlumeA[i].x) / width + 0.45 * n + 0.6 * tn(vec3(x * 7.0, uSeed, uDays * 0.12 + float(i)), 0.0) + 0.25 * sin(x * 2.2 / max(width, 0.01) + n * 2.0);
        float spread = mix(0.55, 1.3, smoothstep(0.0, 0.3, along)), body = along < 1.0 ? exp(-y * y / (spread * spread)) * smoothstep(1.0, 0.7, along) * smoothstep(0.0, 1.5 * width, x + 0.3 * width * n) : 0.0; // (it begins under the head, not at a line)
        // White tops stand out of it, fewer and thinner towards its end.
        float wake = smoothstep(0.35, 1.0, body * 1.15 + 0.55 * n2 + 0.25 * n - 0.45 * along) * mix(1.0, 0.55, along);
        float r = length(vec2(ahead * cos(lat) / 1.35, lat - uPlumeA[i].x)) / (width * (1.0 + 0.3 * n + 0.18 * n2));
        float head = smoothstep(1.05, 0.7, r) * uPlumeB[i].y;
        // Between the white tops, holes down to darker air.
        col *= 1.0 - 0.4 * strength * body * smoothstep(0.0, 0.6, -n2);
        // (Tops of towers in the light, and the dips between them.)
        vec3 white = vec3(0.97, 0.96, 0.93) * clamp(0.76 + 0.34 * n2 + 0.16 * n, 0.5, 1.0);
        col = mix(col, white, clamp(max(wake * strength * 0.85, head * (0.9 + 0.1 * smoothstep(-0.5, 0.0, n2))), 0.0, 1.0));
        gFresh = max(gFresh, uPlumeB[i].y * smoothstep(2.2, 0.6, r));
        gWake = max(gWake, wake * strength);
    }
    return col;
}


// Over the poles there are no bands. The planet's turning keeps the eddies small and lets them drift
// polewards, where the greatest gather: round one in the middle, or inside a jet with six sides.
vec3 polarAlbedo(vec3 col, vec3 d, float colat) {
    int side = d.z > 0.0 ? 0 : 1;
    float pole = side == 0 ? 1.0 : -1.0, lon = atan(d.y, d.x), k = smoothstep(0.66, 0.42, colat), slide = uDays * 0.11;
    vec3 deep = mix(uBand[1], uBand[2], 0.5) * vec3(0.5, 0.62, 0.86), pale = mix(uBand[0], vec3(0.9), 0.35) * vec3(0.94, 0.98, 1.04);
    // The nearest of the cyclones winds up what is around it, tighter and tighter towards its eye, and
    // turns in itself like a wheel.
    vec3 q = d, hub = vec3(0.0, 0.0, pole);
    float near = 9.0, spin = 0.0, size = 1.0;
    if (uHexagon[side] == 0)
        for (int i = 0; i < uCyclones[side]; i++) {
            vec4 C = uCyclone[side * 9 + i];
            vec3 c = normalize(vec3(C.xy, pole));
            float r = distance(d, c) / C.z;
            if (r < near) near = r, hub = c, spin = C.w, size = C.z;
            q = turnAbout(q, c, -pole * 2.6 * exp(-r * r * 0.55));
        }
    q = eddies(q, 7.0, 0.7, slide);
    q = eddies(q, 19.0, 0.6, slide * 1.6);
    q = eddies(q, 50.0, 0.42, slide * 2.2);
    q = eddies(q, 130.0, 0.28, slide * 3.0);
    float fil = tfbm(q * vec3(16.0, 16.0, 30.0) + vec3(uSeed, slide, 0.0), gPx * 75.0) * 1.7, fine = tfbm(q * 70.0 + vec3(uSeed, slide * 2.0, 0.0), gPx * 170.0) * 1.6;
    vec3 polar = mix(deep, pale, smoothstep(-0.75, 1.15, fil + 0.35 * fine)) * (1.0 + 0.1 * fine);
    if (uHexagon[side] == 1) {
        const float S = PI / 3.0;
        float a = mod(lon + uHexTurn[side], S) - 0.5 * S;
        // (Waves run along its sides.)
        float edge = 0.295 * cos(0.5 * S) / cos(a) + 0.002 * sin(lon * 18.0 - uDays * 1.9) + 0.004 * tn(vec3(lon * 4.0, uDays * 0.1, uSeed), 0.0);
        float off = (colat - edge) + 0.006 * fine, rings = tfbm(vec3((colat + 0.004 * fil) * 60.0, uSeed + pole, uDays * 0.01), gPx * 60.0);
        // Inside another air than outside: smoother, in thin rings, darker towards the eye.
        vec3 inner = mix(deep, pale, clamp(0.38 + 1.1 * rings + 0.22 * fil, 0.0, 1.0)) * mix(0.72, 1.0, smoothstep(0.0, 0.2, colat));
        polar = mix(inner, mix(polar, col, 0.45), smoothstep(-0.012, 0.012, off));
        polar *= 1.0 + 0.22 * exp(-pow((off - 0.004) / 0.009, 2.0)) - 0.2 * exp(-pow((off + 0.014) / 0.008, 2.0));
        float r = colat / 0.045;
        near = r;
        spin = uDays * 1.0;
        size = 0.045;
    }
    if (near < 1.6) {
        vec3 e1 = normalize(cross(vec3(0.0, 1.0, 0.0), hub)), e2 = cross(hub, e1), dd = d - hub;
        vec2 l = vec2(dot(dd, e1), dot(dd, e2)) / size;
        float wind = pole * (spin + 2.4 / (near + 0.22)), c = cos(wind), s = sin(wind);
        vec2 w = vec2(c * l.x - s * l.y, s * l.x + c * l.y);
        float px = gPx / size, arm = tfbm(vec3(w * 1.9, uSeed + hub.x * 40.0 + uDays * 0.03), px * 2.0) * 1.8, wisp = tfbm(vec3(w * 7.0, uSeed + hub.y * 40.0 + uDays * 0.05), px * 7.0) * 1.5;
        vec3 cy = mix(deep * 0.92, pale * 1.04, smoothstep(-0.4, 0.55, arm + 0.5 * wisp)) * (1.0 + 0.14 * wisp);
        cy *= 1.0 - 0.62 * exp(-near * near * 38.0) + 0.12 * exp(-pow((near - 0.24) / 0.09, 2.0)); // the eye, and its bright wall
        polar = mix(polar, cy, smoothstep(1.45, 0.75, near + 0.2 * fil));
    }
    return mix(col, polar, k);
}

vec3 giantAlbedo(vec3 d) {
    // The bands curl round the great vortices.
    vec3 dw = d;
    for (int i = 0; i < uVortices; i++) {
        vec4 A = uVortexA[i];
        float away = distance(d, A.xyz) / A.w;
        if (away > 3.2) continue;
        dw = normalize(turnAbout(dw, A.xyz, 1.3 * uVortexB[i].x * exp(-away * away * 0.45) * (A.z > 0.0 ? 1.0 : -1.0)));
    }
    float colat = acos(clamp(abs(d.z), 0.0, 1.0));
    vec3 col = mix(bandAlbedo(dw, uPhase1, uEpoch1), bandAlbedo(dw, uPhase0, uEpoch0), uPhaseW);
    col = outbreaks(col, d);
    gOval = 0.0;
    // Vortices: ovals drifting with their jet and turning, their clouds wound up inside.
    for (int i = 0; i < uVortices; i++) {
        vec3 sc = uVortexA[i].xyz;
        float R = uVortexA[i].w, strength = uVortexB[i].x, red = uVortexB[i].y;
        vec3 dd = d - sc;
        if (dot(dd, dd) > R * R * 8.0 || strength <= 0.0) continue;
        vec3 e1 = normalize(cross(vec3(0.0, 0.0, 1.0), sc)), e2 = cross(sc, e1);
        vec2 l = vec2(dot(dd, e1), dot(dd, e2) * uVortexB[i].z) / R; // ovals stretched east-west
        float r = length(l);
        if (r > 1.5) continue;
        float px = gPx / R, turn = uVortexB[i].w + (1.0 - r) * 3.2 * sign(sc.z), c = cos(turn), s = sin(turn);
        vec2 w = vec2(c * l.x - s * l.y, s * l.x + c * l.y);
        // (Rings, broken up by eddies on its rim.)
        float rings = tfbm(vec3(r * 7.0, w * 1.1) + vec3(0.0, uSeed + float(i), uDays * 0.03), px * 7.0) * 1.6, wisp = tfbm(vec3(w * 6.0, uSeed + float(i) * 3.0 + uDays * 0.05), px * 6.0) * 1.4;
        vec3 white = vec3(0.93, 0.91, 0.86), brick = uBand[3] * vec3(1.05, 0.78, 0.68);
        vec3 sCol = (uIceGiant == 1 ? col * vec3(0.42, 0.52, 0.7) : mix(white, brick, red)) * (0.9 + 0.2 * rings + 0.12 * wisp);
        col = mix(col, sCol, smoothstep(1.05, 0.72, r + 0.12 * wisp) * 0.9 * strength);
        gOval = max(gOval, smoothstep(1.1, 0.6, r) * strength);
        col *= 1.0 - 0.17 * strength * smoothstep(1.3, 1.02, r) * smoothstep(0.84, 1.0, r); // dark collar
        // Air pushed up over the storm freezes into bright companion clouds, which change from day to day.
        if (uIceGiant == 1) {
            float rim = exp(-pow((r - 1.02) / 0.1, 2.0)) * smoothstep(0.1, 0.9, l.y * sign(sc.z)) * smoothstep(0.3, 0.6, 0.5 + 0.5 * tn(vec3(l * 5.0, uSeed + uDays * 0.8), px * 5.0) + 0.3 * wisp);
            col = mix(col, vec3(0.97), rim * 0.8 * strength);
        }
    }
    if (uIceGiant == 1) {
        // Methane ice drawn out along the winds, clouds of a day or two.
        float lat = asin(clamp(d.z, -1.0, 1.0));
        float belt = smoothstep(0.35, 0.75, sin(lat * 5.0 + uSeed * 2.0 + 0.7 * sin(uYears * 0.4)) * 0.5 + 0.5);
        vec3 q0 = eddies(spinZ(d, uIce0 * 4e-6 * jetAt(lat)), 20.0, 0.3, uDays * 0.2), q1 = eddies(spinZ(d, uIce1 * 4e-6 * jetAt(lat)), 20.0, 0.3, uDays * 0.2);
        float n = tfbm(vec3(q0.xy * 5.0, q0.z * 34.0 + uIce0 * 4e-6) + uSeed + uIceEpoch0, gPx * 34.0) * uIceW + tfbm(vec3(q1.xy * 5.0, q1.z * 34.0 + uIce1 * 4e-6) + uSeed + uIceEpoch1, gPx * 34.0) * (1.0 - uIceW);
        col = mix(col, vec3(0.96, 0.98, 1.0), smoothstep(0.2, 0.46, n) * belt * 0.7);
        // The pole that has summer brightens under a hood of haze.
        float summer = smoothstep(0.1, 0.75, uSunZ * sign(d.z)) * smoothstep(0.75, 0.35, colat);
        col = mix(col, vec3(0.9, 0.96, 1.0), 0.28 * summer);
    } else if (colat < 0.68) col = polarAlbedo(col, d, colat);
    return max(col, vec3(0.0));
}

#endif
