// The clouds of gas and ice giants: what colour they are at a place, how closed and how high. One
// description for every distance, with more and more detail the nearer one is: the globe
// (system/giant.frag), the sky close by where it is far off (giant/sky.frag), and the maps that the clouds
// one flies among are made from (giant/map.comp).
// Needs PI.
#ifndef GIANT_CLOUDS_GLSL
#define GIANT_CLOUDS_GLSL

uniform sampler3D uNoise3D;
uniform sampler3D uSlope3D; // its slope, see Renderer::slope3D()
uniform vec3 uBand[4];
uniform float uTurb;
uniform float uSeed;
// The bands, see giants::band().
const int BANDS = 44;
uniform float uBandF;            // bands to a radian
uniform vec4 uBandLook[BANDS];   // place in the palette, brightness, how restless, how high
uniform float uBandTurn[BANDS];  // how far each has gone round the planet (rad)
uniform float uBandSpin[BANDS];  // and how fast it does (rad/s)
uniform float uRoll[8];          // how far the eddies of each size have moved through their pattern (cells)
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

// Which band a latitude is in, and how far across it.
float bandX(float lat) { return float(BANDS / 2) + uBandF * (lat + 0.075 * sin(5.3 * lat + uSeed) + 0.048 * sin(11.7 * lat + 2.0 * uSeed)) + 0.5 + 0.2 * sin(uSeed * 9.1); }
float jetAt(float lat) {
    float u = bandX(lat) - 0.5, k = floor(u);
    int i = clamp(int(k), 0, BANDS - 2);
    return mix(uBandSpin[i], uBandSpin[i + 1], smoothstep(0.3, 0.7, u - k));
}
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

// How much of things of which there are `many` to a radian can be told apart. (Those smaller than the clouds
// are high are none of the map's business: close by they would stand there like bristles.)
uniform float uRkm, uCell;       // radius of the planet (km), size of the clouds: 1 for Jupiter
float seen(float many) { return (1.0 - smoothstep(0.2, 0.55, gPx * many * 1.5)) * (1.0 - smoothstep(0.6, 1.5, many * 34.0 * uCell / uRkm)); }

// One push of the eddies of size s: along the slopes of a noise turned by a right angle, as wind goes round
// highs and lows. (They are longer than high, like all there.)
const vec3 LONG = vec3(1.0, 1.0, 2.2);
vec3 whirl(vec3 d, int s, float many, float strength) {
    float on = seen(many);
    if (on <= 0.0) return vec3(0.0);
    vec3 p = d * LONG * many + uSeed * vec3(3.1, 1.7, 2.3) + float(s) * vec3(5.3, 2.9, 7.7) + uRoll[s] * vec3(0.625, 0.5, 0.625);
    vec3 g = (textureLod(uSlope3D, p * 0.0625, log2(max(gPx * many * 1.5, 0.2) * 12.0)).rgb - 0.5) * 5.4;
    return cross(d, g * LONG) * (strength * on / many);
}
// What the wind carries along, drawn out so many times.
float dye(vec3 d, int s, float many, float drawn) {
    float on = seen(many);
    return on <= 0.0 ? 0.0 : on * tn(d * vec3(1.0, 1.0, drawn) * many + uSeed * vec3(1.3, 2.7, 0.9) + float(s) * vec3(3.7, 6.1, 1.9) + uRoll[s] * vec3(0.5, 0.625, 0.625), gPx * many * sqrt(drawn));
}

// Where the air has come from (giant/flow.comp): even bands, odd bands.
uniform samplerCube uFlow0, uFlow1;
uniform int uFlowOn;
const float FLOW_SHEAR = 3.0; // how far the winds have drawn it out (in widths of a band)

float gHigh = 0.0;  // how high and closed the clouds are at the place (about -1..1)
float gLost = 0.0;  // how much of its ups and downs is too small to be seen
float gFine = 0.0;  // the smaller ones among them
float gHeap = 0.0;  // 0..1: here they well up in heaps
vec3 gDrift = vec3(0.0); // from how far off the winds have brought the air at the place
float gDrawn = 1.0;      // how thin they have drawn it

// The bands. Each drifts as a whole; between two of them both patterns meet.
vec3 bandsAt(vec3 d) {
    float lat = asin(clamp(d.z, -1.0, 1.0)), u = bandX(lat) - 0.5, k = floor(u), f = u - k, w = smoothstep(0.3, 0.7, f), M = uBandF;
    int i0 = clamp(int(k), 0, BANDS - 2);
    // Where the winds rub against each other it is wilder than in the middle of a band.
    float restless = uTurb * (mix(uBandLook[i0].z, uBandLook[i0 + 1].z, w) + 0.45 * exp(-pow((f - 0.5) / 0.22, 2.0)));
    float shift = 0.0, streak = 0.0, fine = 0.0, heaps = 0.0;
    gDrift = vec3(0.0);
    gDrawn = 0.0;
    for (int n = 0; n < 2; n++) {
        float part = n == 0 ? 1.0 - w : w;
        if (part < 0.02) continue;
        vec3 q = spinZ(d, -uBandTurn[i0 + n]);
        // The smallest eddies: they sit on the greater ones and are not drawn out by them.
        vec3 a = q;
        a = normalize(a + whirl(a, 5, M * 110.0, 0.1 * (0.5 + 0.5 * restless)));
        a = normalize(a + whirl(a, 4, M * 44.0, 0.11 * (0.4 + 0.6 * restless)));
        a = normalize(a + whirl(a, 3, M * 17.0, 0.13 * (0.3 + 0.7 * restless)));
        vec4 from = uFlowOn == 0 ? vec4(0.0, 0.0, 0.0, 1.0) : ((i0 + n) & 1) == 0 ? textureLod(uFlow0, a, 0.0) : textureLod(uFlow1, a, 0.0);
        vec3 e = normalize(a + from.xyz);
        shift += part * (asin(clamp(e.z, -1.0, 1.0)) - lat);
        gDrift += part * spinZ(e - q, uBandTurn[i0 + n]);
        gDrawn += part * sqrt(max(from.w, 1.0));
        // (What has been drawn out is thin: threads narrower than a pixel melt together.)
        float px = gPx;
        gPx *= sqrt(max(from.w, 1.0));
        streak += part * (0.42 * dye(e, 0, M * 1.3, 2.5) + 0.46 * dye(e, 1, M * 3.7, 2.5) + 0.42 * dye(e, 2, M * 10.0, 2.5) + 0.36 * dye(e, 3, M * 27.0, 2.5));
        gPx = px;
        // Clouds in banks and heaps.
        heaps += part * (0.6 * dye(a, 3, M * 26.0, 1.6) + 0.8 * dye(a, 4, M * 60.0, 1.4) + 0.3 * dye(a, 5, M * 150.0, 1.3) + 0.9 * dye(e, 1, M * 2.1, 1.5) - 0.12);
        fine += part * (0.14 * dye(a, 3, M * 30.0, 3.5) + 0.2 * dye(a, 4, M * 78.0, 3.0) + 0.27 * dye(a, 5, M * 200.0, 2.4) + 0.3 * dye(a, 6, M * 520.0, 1.8));
    }
    float both = 1.0 / sqrt(w * w + (1.0 - w) * (1.0 - w)); // (two patterns laid together have less contrast than one)
    shift *= both;
    streak *= both;
    fine *= both;
    float unseen = 0.35 * (1.0 - seen(M * 60.0));
    gHeap = smoothstep(0.26 - unseen, 0.74 + unseen, heaps * both) * (1.0 - 0.55 * (1.0 - seen(M * 60.0)));
    // Edges are sharp, most of them: what wavers is the line they follow.
    float x = bandX(lat + shift) + 0.1 * streak, edge = floor(x + 0.5), soft = fract(sin(edge * 12.9 + uSeed * 7.1) * 43758.5), width = 0.05 + 0.4 * soft * soft * soft, side = smoothstep(-width, width, x - edge);
    int i1 = clamp(int(edge), 1, BANDS - 1);
    vec4 A = uBandLook[i1 - 1], B = uBandLook[i1];
    vec3 col = mix(bandColor(A.x) * A.y, bandColor(B.x) * B.y, side);
    float level = mix(A.w, B.w, side);
    // Threads of the neighbours' colours, and of what wells up from below.
    vec3 other = side > 0.5 ? bandColor(A.x) * A.y : bandColor(B.x) * B.y;
    col = mix(col, other, 0.55 * smoothstep(0.18, 0.5, streak * (side > 0.5 ? 1.0 : -1.0)));
    col *= 1.0 + 0.55 * streak + 0.15 * fine;
    vec4 lost = vec4(0.14, 0.2, 0.27, 0.3) * (1.0 - vec4(seen(M * 30.0), seen(M * 78.0), seen(M * 200.0), seen(M * 520.0)));
    gLost = 0.42 * length(lost);
    gFine = fine;
    gHigh = level + 0.75 * streak + fine;
    return col;
}

// How freshly it boils up at a place: 0..1 (lightning goes with it).
float gFresh = 0.0;
float gFreshAt = 9.0; // how far off the nearest of that begins (rad)
float gTops = 0.0;  // where the white tops of the nearest outbreak stand: 0..1
float gWake = 0.0, gOval = 0.0; // the same for the wake of an outbreak, and the inside of a great oval

// Convective outbreaks: white heads, and wakes torn up by the shear.
vec3 outbreaks(vec3 col, vec3 d) {
    float lat = asin(clamp(d.z, -1.0, 1.0)), lon = atan(d.y, d.x);
    gFresh = gWake = 0.0;
    gFreshAt = 9.0;
    gTops = 0.0;
    for (int i = 0; i < 5; i++) {
        float strength = uPlumeB[i].x, width = uPlumeA[i].w;
        if (strength <= 0.0) continue;
        if (uPlumeB[i].y > 0.0) gFreshAt = min(gFreshAt, max(distance(d, vec3(cos(uPlumeA[i].x) * vec2(cos(uPlumeA[i].y), sin(uPlumeA[i].y)), sin(uPlumeA[i].x))) - width * 4.0, 0.0));
        if (abs(lat - uPlumeA[i].x) > width * 3.5) continue;
        // It churns: the winds of its band draw it out and fold it, and eddies of its own roll up what is in it.
        float way = sign(uPlumeA[i].z), len = abs(uPlumeA[i].z), m = 1.0 / max(width, 0.01);
        // (What is finer than those folds is too young to have been drawn into them.)
        vec3 q0 = spinZ(d, -uPlumeA[i].y), drift = spinZ(gDrift, -uPlumeA[i].y), own = whirl(q0, 5, m * 3.2, 0.24);
        own += whirl(normalize(q0 + own), 6, m * 8.5, 0.14);
        vec3 q = normalize(q0 + drift * 0.6 + own), young = normalize(q0 + drift * 0.12 + own);
        float la = asin(clamp(q.z, -1.0, 1.0)), x = mod(atan(q.y, q.x) * way, 2.0 * PI), ahead = x > PI ? x - 2.0 * PI : x; // (negative: before the head)
        vec3 at = vec3(q.xy * 0.55, q.z) * (1.1 * m) + vec3(uSeed, float(i) * 7.0, uDays * 0.25);
        float px = gPx * m * gDrawn, n = tfbm(at, px * 1.1) * 2.0, n2 = tfbm(at * 3.1 + 5.0, px * 3.4) * 2.0, n3 = tfbm(vec3(young.xy * 0.55, young.z * 1.4) * (9.9 * m) + vec3(uSeed, float(i) * 7.0, uDays * 0.8), gPx * m * 14.0) * 2.0;
        float along = x / len, y = (la - uPlumeA[i].x) * m + 0.35 * n;
        float spread = mix(0.55, 1.3, smoothstep(0.0, 0.3, along)), body = along < 1.0 ? exp(-y * y / (spread * spread)) * smoothstep(1.0, 0.7, along) * smoothstep(0.0, 1.5 * width, x + 0.3 * width * n) : 0.0; // (it begins under the head, not at a line)
        // White tops stand out of it, fewer and thinner towards its end.
        float wake = smoothstep(0.35, 1.0, body * 1.15 + 0.5 * n2 + 0.25 * n + 0.2 * n3 - 0.45 * along) * mix(1.0, 0.55, along);
        float r = length(vec2(ahead * cos(lat) / 1.35, la - uPlumeA[i].x)) / (width * (1.0 + 0.25 * n));
        float head = smoothstep(1.1, 0.6, r + 0.25 * n2 + 0.12 * n3) * uPlumeB[i].y;
        // Between the white tops, holes down to darker air.
        col *= 1.0 - 0.4 * strength * body * smoothstep(0.0, 0.6, -n2);
        // (Tops of towers in the light; what has sunk between them is older and browner.)
        float tops = smoothstep(-0.1, 1.1, 0.5 + 0.9 * n2 + 0.6 * n3 + 0.3 * n);
        vec3 white = mix(vec3(0.6, 0.545, 0.48), vec3(0.98, 0.97, 0.94), tops);
        col = mix(col, white, clamp(max(wake * strength * 0.85, head), 0.0, 1.0));
        float flat_ = 1.0 / (1.0 + 0.5 * max(gDrawn - 1.3, 0.0)); // (what has been drawn out into threads lies low)
        gHigh = mix(gHigh, 0.45 + (0.4 * tops - 0.2) * flat_ + 0.6 * gFine, head);
        gTops = max(gTops, smoothstep(0.25, 1.0, head) * (0.7 + 0.3 * tops) / (1.0 + 0.35 * max(gDrawn - 2.8, 0.0)));
        gFresh = max(gFresh, uPlumeB[i].y * smoothstep(2.2, 0.6, r));
        gWake = max(gWake, wake * strength * flat_);
    }
    return col;
}


// Over the poles there are no bands. The planet's turning keeps the eddies small and lets them drift
// polewards, where the greatest gather: round one in the middle, or inside a jet with six sides.
vec3 polarAlbedo(vec3 col, vec3 d, float colat) {
    int side = d.z > 0.0 ? 0 : 1;
    float pole = side == 0 ? 1.0 : -1.0, lon = atan(d.y, d.x), k = smoothstep(0.52, 0.36, colat + 0.03 * gFine), slide = uDays * 0.11;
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
    float bright = smoothstep(-0.75, 1.15, fil + 0.35 * fine);
    vec3 polar = mix(deep, pale, bright) * (1.0 + 0.1 * fine);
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
        float lit = smoothstep(-0.4, 0.55, arm + 0.5 * wisp);
        vec3 cy = mix(deep * 0.92, pale * 1.04, lit) * (1.0 + 0.14 * wisp);
        bright = mix(bright, lit * (1.0 - exp(-near * near * 38.0)), smoothstep(1.45, 0.75, near + 0.2 * fil));
        cy *= 1.0 - 0.62 * exp(-near * near * 38.0) + 0.12 * exp(-pow((near - 0.24) / 0.09, 2.0)); // the eye, and its bright wall
        polar = mix(polar, cy, smoothstep(1.45, 0.75, near + 0.2 * fil));
    }
    gHigh = mix(gHigh, 1.5 * bright - 0.7 + gFine, k);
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
    vec3 col = bandsAt(dw);
    float whole = 0.0; // how far an oval has taken over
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
        float in_ = smoothstep(1.05, 0.72, r + 0.12 * wisp) * 0.9 * strength;
        col = mix(col, sCol, in_);
        gHigh = mix(gHigh, (uIceGiant == 1 ? -0.3 : 0.6) + 0.35 * rings + 0.3 * wisp + 0.7 * gFine, in_);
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
        float ice = smoothstep(0.2, 0.46, n) * belt * 0.7;
        col = mix(col, vec3(0.96, 0.98, 1.0), ice);
        gHigh = max(gHigh, mix(gHigh, 0.9, ice));
        // The pole that has summer brightens under a hood of haze.
        float summer = smoothstep(0.1, 0.75, uSunZ * sign(d.z)) * smoothstep(0.75, 0.35, colat);
        col = mix(col, vec3(0.9, 0.96, 1.0), 0.28 * summer);
    } else if (colat < 0.55) col = polarAlbedo(col, d, colat);
    col = outbreaks(col, d);
    return max(col, vec3(0.0));
}

// All that is to be known of the clouds at a place.
uniform int uCells;
uniform vec4 uCellA[40];         // thunderstorms: direction (body frame), radius of the tower (km)
uniform vec4 uCellB[40];         // how far grown 0..1, radius of the anvil (km), its thickness 0..1, a number of its own
uniform vec3 uAlong;             // where the anvils trail off to
const float FACE_RELIEF = 0.8; // how strongly slopes show from afar

struct Face {
    vec3 colour;                 // of the band
    float cover, lift;           // how closed the upper clouds are; how much higher (lower) than usual they stand (uU)
    float tower, anvil, away;    // of thunderstorms, and how far off the next one is (km)
};

Face giantFace(vec3 d) {
    Face F;
    F.colour = giantAlbedo(d);
    float high = max(gHigh, 1.1 * gWake);
    F.cover = smoothstep(-0.2 - gLost, 0.2 + gLost, high);
    F.lift = mix(-0.75, 0.45, smoothstep(-0.7, 1.0, high)) + 0.45 * gOval + 0.3 * gWake + 0.85 * gHeap * F.cover;
    F.away = gFreshAt * uRkm;
    F.tower = F.anvil = 0.0;
    // A great outbreak is a crowd of towers, every one at another height, under lids that run together.
    if (gFresh > 0.0) {
        float many = uRkm / (190.0 * uCell), crowd = tn(d * many + vec3(uSeed, 0.0, uDays * 1.7), gPx * many) + 0.6 * tn(d * many * 2.3 + vec3(uDays * 2.9, uSeed, 0.0), gPx * many * 2.3);
        F.tower = gFresh * gTops * clamp(0.36 + 1.05 * crowd, 0.0, 1.0);
        F.anvil = gFresh * smoothstep(0.1, 0.6, gTops) * clamp(0.2 + 0.95 * tn(d * many * 0.4 + vec3(uDays * 1.1, 5.0, uSeed), gPx * many * 0.4), 0.0, 0.8);
    }
    for (int i = 0; i < uCells; i++) {
        vec3 dd = (d - uCellA[i].xyz) * uRkm;
        float r = length(dd), R = uCellA[i].w, A = uCellB[i].y, reach = max(R * 1.9, A * 1.9);
        F.away = min(F.away, max(r - reach, 0.0));
        if (r > reach) continue;
        // (A cluster of towers, not a cylinder.)
        vec3 e = normalize(cross(vec3(0.0, 0.0, 1.0), uCellA[i].xyz)), n = cross(uCellA[i].xyz, e);
        float th = atan(dot(dd, n), dot(dd, e)), s = uCellB[i].w * 6.2832;
        float rag = 1.0 + 0.2 * sin(2.0 * th + s) + 0.14 * sin(3.0 * th + s * 2.7) + 0.1 * sin(5.0 * th + s * 5.1);
        F.tower = max(F.tower, uCellB[i].x * smoothstep(1.25, 0.25, r / (R * rag)));
        vec3 a = dd - uAlong * A * 0.55;
        float along = dot(a, uAlong), across = length(a - uAlong * along);
        // (Its lid is torn at the edges, and trails off in shreds.)
        float torn = tfbm(dd / (A * 0.7) + s * vec3(3.0, 5.0, 7.0), gPx * uRkm / (A * 0.7)), out_ = length(vec2(along * 0.8, across * 1.35)) / A;
        F.anvil = max(F.anvil, uCellB[i].z * smoothstep(0.0, 0.6, 1.0 - out_ + 1.5 * torn * smoothstep(0.1, 0.7, out_)));
    }
    F.cover = max(F.cover, smoothstep(0.1, 0.6, F.tower));
    return F;
}

// White ice on what stands highest, the colour of the band in the rest, darker the deeper (hh: height, uU).
vec3 topTint(vec3 colour, float hh, float storm) {
    vec3 c = min(colour * 1.1, vec3(1.0));
    c *= mix(c, vec3(1.0), 0.15) * 1.12 * mix(vec3(0.72, 0.6, 0.5), vec3(1.0), smoothstep(-0.9, 0.0, hh));
    // (The greys of a great outbreak keep their lights and shades.)
    float most = max(colour.r, max(colour.g, colour.b)), least = min(colour.r, min(colour.g, colour.b));
    float own = 0.85 * smoothstep(0.32, 0.22, 1.0 - least / max(most, 0.01)) * smoothstep(0.4, 0.55, most);
    return mix(c, vec3(0.96, 0.95, 0.93), max(0.8 * smoothstep(0.1, 0.45, storm), 0.45 * smoothstep(0.15, 0.75, hh)) * (1.0 - own));
}
vec3 deepTint(vec3 colour) { return mix(colour * vec3(0.8, 0.62, 0.46), vec3(0.46, 0.3, 0.18), 0.45); }

// What a place looks like from so far that its clouds are a surface: of the light on it (sun: on a level
// place; sky), and how much more or less of the sun its slopes get.
vec3 faceLight(Face F, vec3 sun, vec3 sky, float slope) {
    float storm = F.tower + F.anvil;
    vec3 top = topTint(F.colour, F.lift * 0.5 + 0.1, storm) * (sun * clamp(1.0 - slope, 0.35, 1.5) + sky);
    vec3 deep = deepTint(F.colour) * (sun * 0.62 + sky * 0.8) * 0.8;
    return mix(deep, top, max(F.cover, smoothstep(0.05, 0.3, F.anvil))) * 0.93; // (billows throw little shadows on each other)
}
float faceHeight(Face F) { return F.lift * 0.5 * F.cover + 1.1 * smoothstep(0.05, 0.6, F.tower) + 0.9 * smoothstep(0.05, 0.4, F.anvil) * (1.0 - smoothstep(0.05, 0.6, F.tower)) - 0.8 * (1.0 - F.cover); } // (uU)

#endif
