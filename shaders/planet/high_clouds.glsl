// The thin clouds above the main layer, each drawn where the ray crosses its
// height. Middle: altostratus sheets, altocumulus in rows of tufts, and lens
// clouds standing over windy mountains. High: ice clouds, as streaks (cirrus), a
// veil that puts a halo round the sun (cirrostratus) or fine ripples
// (cirrocumulus). For the atmosphere pass: uses its uniforms.
uniform samplerCube uHigh;   // r high amount, g its kind, b middle amount, a its kind
uniform samplerCube uHighNext; // the map after it (see cloudsAt in haze.glsl)
uniform int uHasHigh;
uniform vec2 uHighR;         // radii of the middle and high layers (m)
uniform float uWindStrong;   // 0..1: enough wind over the mountains for standing waves
uniform sampler3D uCloudNoise; // b: round cells, 8 to a tile, 1 in their middles (cloud_noise.comp)
#include "planet/orography.glsl"

float hcNoise(vec3 p, float period, float foot) { return textureLod(uNoise3D, p / period, max(log2(foot * 128.0 / period), 0.0)).r; }
float hcNoiseG(vec3 p, float period, float foot) { return textureLod(uNoise3D, p / period, max(log2(foot * 128.0 / period), 0.0)).g; }

// Small heaps side by side, about `pitch` metres apart, lined up in rolls across the
// (mostly east-west) wind: how thick the cloud is at a point, 0..1. Where the layer
// is weak (fill near 0) only the middles of the strongest heaps are left, small and
// thin, so that a patch dissolves towards its edge; where it is strong they nearly
// touch, with thin lanes between them. Never a sheet with holes in it. `soft` is how
// gently a heap thins out towards its rim.
// All periods here must divide the 688 km at which the drift wraps (p jumps by that much
// along an axis), the stretched axis included, or the whole sky changes at once.
const float DRIFT_WRAP = 688000.0;
float heaps(vec3 p, float pitch, float fill, float soft, float foot) {
    if (fill <= 0.0) return 0.0;
    vec3 q = p * vec3(1.0, 1.0, 0.8);
    float tiles = 5.0 * floor(DRIFT_WRAP / (pitch * 8.0 * 5.0) + 0.5);              // (of 5: so 0.8 of it is whole, too)
    float bend = DRIFT_WRAP / floor(DRIFT_WRAP / (pitch * 90.0) + 0.5);
    float roll = DRIFT_WRAP / (25.0 * max(floor(DRIFT_WRAP / (pitch * 38.0 * 25.0) + 0.5), 1.0)); // (of 25: 0.24 of it)
    // (Bent a little, so that neither the cells nor their repetition look regular; more
    // would draw the heaps out into slivers.)
    q += (vec3(hcNoise(p, bend, foot), hcNoiseG(p, bend, foot), hcNoise(p.yzx, bend, foot)) - 0.5) * pitch * 1.3;
    float rolls = hcNoise(q * vec3(1.0, 1.0, 0.3), roll, foot) - 0.5;
    float f = clamp(fill + rolls * 1.1 * (1.0 - 0.5 * fill), 0.0, 1.0);
    float cell = textureLod(uCloudNoise, q * (tiles / DRIFT_WRAP), max(log2(foot * 16.0 / pitch), 0.0)).b;
    float th = mix(0.8, 0.12, f);
    return smoothstep(th, th + soft, cell) * smoothstep(0.0, 0.35, f);
}

// How strong the tufted middle cloud is about a point: patches some km across.
float altoFill(vec3 p, float amt, float foot) {
    return smoothstep(0.2, 1.0, amt * 0.95 + (hcNoise(p, 86000.0, foot) - 0.5) * 1.5 + (hcNoiseG(p, 43000.0, foot) - 0.5) * 0.8);
}
const float ALTO_PITCH = 720.0, ALTO_SOFT = 0.9, CIRRO_PITCH = 270.0, CIRRO_SOFT = 0.85;

// Light (for unit sunlight, times opacity) and opacity of layer k where the ray
// crosses it at pw (from the planet's centre, world axes), t metres away.
vec4 highCloud(int k, vec3 pw, float t, vec3 rd) {
    vec3 pb = transpose(uBodyRot) * pw, sb = transpose(uBodyRot) * uSunDir;
    vec3 up = normalize(pb);
    float wlod = max(log2(t * 0.0013 / (uAtmR * 0.00153)), 0.0);
    vec4 W = textureLod(uHigh, up, wlod);
    if (uWeatherMix > 0.0) W = mix(W, textureLod(uHighNext, up, wlod), uWeatherMix);
    float slant = max(abs(dot(normalize(pw), rd)), 0.06);
    float foot = t * 0.0013 / sqrt(slant);
    vec3 p = pb + uHighDrift;
    float mu = dot(up, sb), cosT = dot(rd, uSunDir);
    vec3 T = uHasAtm == 1 ? transmittanceToTop(length(pw), mu) : vec3(1.0);
    float day = smoothstep(-0.1, 0.06, mu);
    float alpha = 0.0, shade = 1.0;
    vec3 extra = vec3(0.0);
    float forward;
    if (k == 0) {
        float amt = W.b, kind = W.a;
        // Lens clouds: smooth almonds in stacks that stay put in the waves behind
        // mountains, long across the (mostly east-west) wind.
        float lens = 0.0, lensH = 0.0;
        if (uOroOn == 1 && dot(up, uOroN) > cos(uOroHalf * 0.8)) {
            // Near the camera, the waves of the very ridges there: a lens on every crest,
            // smooth and long across the wind (so the ridges' small shapes are averaged out),
            // thickest in its middle and thinning evenly to its rim.
            if (uWindStrong > 0.05) {
                vec3 e = normalize(cross(vec3(0.0, 0.0, 1.0), up) + vec3(1e-4, 0.0, 0.0)), n = cross(up, e);
                float crest = 0.0, sum = 0.0;
                for (int i = -3; i <= 3; i++) {
                    float x = float(i), w = exp(-x * x / 5.0);
                    crest += w * oroAt(normalize(up + (n * x * 2000.0 + e * ((i & 1) == 0 ? 900.0 : -900.0)) / uAtmR)).g;
                    sum += w;
                }
                // (Only where the air up there is damp enough; not every crest bears one, and
                // none goes on for more than some kilometres.)
                float part = smoothstep(0.47, 0.72, hcNoise(pb * vec3(1.0, 1.0, 0.75), 129000.0, foot));
                lensH = smoothstep(0.3, 1.0, crest / sum) * part * uWindStrong * smoothstep(0.0, 0.4, amt + 0.1);
                lens = 1.0 - exp(-5.0 * lensH);
            }
        } else if (uHasElev == 1 && uWindStrong > 0.15 && textureLod(uElevCube, up, 1.0).r > 900.0) {
            float lat = asin(clamp(up.z, -1.0, 1.0)), lon = atan(up.y, up.x);
            const float NS = 26000.0, EW = 15000.0;
            float row = floor(lat * uAtmR / NS);
            float cl = max(cos((row + 0.5) * NS / uAtmR), 0.05);
            vec2 cell = vec2(floor(lon * uAtmR * cl / EW + 0.37 * row), row);
            vec2 f = vec2(fract(lon * uAtmR * cl / EW + 0.37 * row), fract(lat * uAtmR / NS)) - 0.5;
            float hc = hash12(cell * 0.731 + 11.0);
            if (hc < 0.38 * uWindStrong) {
                f -= (vec2(hash12(cell + 3.1), hash12(cell + 7.7)) - 0.5) * 0.25;
                f.x += f.y * f.y * 0.5; // bowed downwind
                float d2 = dot(f / vec2(0.16 + 0.1 * hc, 0.34), f / vec2(0.16 + 0.1 * hc, 0.34));
                lensH = max(1.0 - d2, 0.0); // thickness of the almond
                lens = smoothstep(0.0, 0.35, lensH) * 0.95;
            }
        }
        if (amt < 0.02 && lens < 0.01) return vec4(0.0);
        float fill = kind > 0.02 && amt > 0.02 ? altoFill(p, amt, foot) : 0.0;
        float tufts = heaps(p, ALTO_PITCH, fill, ALTO_SOFT, foot);
        float sheet = amt * smoothstep(0.1, 0.6, amt) * (0.75 + 0.5 * (hcNoise(p, 43000.0, foot) - 0.5));
        // (A film of the same cloud hangs between the heaps where they are dense.)
        float film = fill * fill * 0.22;
        alpha = max(mix(sheet * 0.8, film + (0.93 - film) * (1.0 - exp(-4.0 * tufts)), kind), lens * 0.92);
        // Tufts and lenses are lit on the side of the sun.
        if (alpha > 0.01) {
            vec3 side = sb - up * mu;
            vec3 o = side / max(length(side), 1e-3) * ALTO_PITCH * 0.4;
            float toSun = heaps(p + o, ALTO_PITCH, fill, ALTO_SOFT, foot);
            // Bright where the light comes in, grey in the thick of a heap and behind it.
            shade = 1.05 - (0.4 * toSun * smoothstep(0.0, 0.5, tufts) + 0.35 * tufts) * kind - 0.12 * alpha;
            // Thick in the middle, bright at the rim, faintly and unevenly layered towards
            // it (in the middle, seen from above, layers would draw a target).
            if (lens > 0.01) shade = mix(shade, 1.05 - 0.55 * lensH + 0.03 * sin(lensH * 14.0 + hcNoise(p, 21500.0, foot) * 14.0) * smoothstep(0.55, 0.15, lensH)
                                              + 0.22 * (hcNoise(pb * vec3(1.0, 1.0, 3.0), 43000.0, foot) - 0.5), lens);
        }
        forward = 0.55 + 1.3 * pow(max(cosT, 0.0), 10.0) * (1.0 - 0.6 * alpha);
    } else {
        float amt = W.r, kind = W.g;
        if (amt < 0.02) return vec4(0.0);
        // Streaks of falling ice, combed out by the wind shear in a direction that
        // wanders slowly from place to place: noise averaged along it.
        vec3 e = normalize(cross(vec3(0.0, 0.0, 1.0), up) + vec3(1e-4, 0.0, 0.0)), n = cross(up, e);
        float turn = (hcNoise(p, 344000.0, foot) - 0.5) * 5.0;
        vec3 s = e * cos(turn) + n * sin(turn);
        float wide = hcNoise(p, 86000.0, foot) * 0.5 + hcNoise(p, 43000.0, foot) * 0.5, fine = 0.0, hair = 0.0;
        float wS = 1.0 - smoothstep(0.25, 0.55, kind), wR = smoothstep(0.62, 0.85, kind), wV = 1.0 - max(wS, wR);
        for (int i = -3; i <= 3 && wS > 0.0; i++) {
            float x = float(i);
            // (Hooked ends: the fall line curves.)
            vec3 bend = cross(up, s) * x * x;
            fine += hcNoise(p + s * x * 2600.0 + bend * 170.0, 10750.0, foot);
            hair += hcNoise(p + s * x * 1100.0 + bend * 60.0, 2687.5, foot);
        }
        fine /= 7.0;
        hair /= 7.0;
        // Fibres (averaging took most of the contrast out) inside ragged patches.
        float fibre = smoothstep(0.4, 0.66, 0.5 + (fine - 0.5) * 2.3 + (hair - 0.5) * 1.5);
        float patches = smoothstep(0.42, 0.95, amt * 0.8 + (wide - 0.5) * 2.2 + (fine - 0.5) * 1.2);
        float streaks = patches * (0.12 + 0.88 * fibre);
        // Ripples: tiny heaps in rows, in patches with much clear sky between them.
        float ripples = 0.0;
        if (kind > 0.55) {
            float fill = smoothstep(0.25, 1.15, amt * 0.55 + (hcNoise(p, 86000.0, foot) - 0.5) * 2.4 + (hcNoise(p, 34400.0, foot) - 0.5) * 0.9 + 0.12);
            float film = fill * 0.3;
            ripples = film + (1.0 - film) * heaps(p, CIRRO_PITCH, fill, CIRRO_SOFT, foot);
        }
        float veil = amt * (0.75 + 0.5 * (wide - 0.5));
        alpha = streaks * 0.62 * wS + ripples * 0.5 * wR + veil * 0.34 * wV + veil * 0.05;
        forward = 0.5 + 2.2 * pow(max(cosT, 0.0), 6.0);
        // Hexagonal ice crystals bend sunlight by at least 22 degrees: a halo, red
        // inside, and bright spots beside a low sun (flat crystals falling level).
        float ice = (veil * (wV + 0.25 * wS)) * day;
        if (ice > 0.01 && cosT > 0.85) {
            float ang = acos(clamp(cosT, -1.0, 1.0)) * 57.2958;
            vec3 ring = exp(-pow((vec3(ang) - vec3(21.7, 22.1, 22.6)) / vec3(0.55, 0.65, 0.95), vec3(2.0)));
            ring += vec3(0.25) * smoothstep(22.0, 23.5, ang) * exp(-max(ang - 23.0, 0.0) * 0.22) * smoothstep(31.5, 26.0, ang);
            vec3 upW = normalize(pw);
            float same = exp(-pow((asin(clamp(dot(rd, upW), -1.0, 1.0)) - asin(clamp(dot(uSunDir, upW), -1.0, 1.0))) * 57.2958 / 0.8, 2.0));
            vec3 dog = exp(-pow((vec3(ang) - vec3(22.2, 22.8, 23.6)) / vec3(0.6, 0.7, 1.3), vec3(2.0))) * same * smoothstep(0.75, 0.3, mu) * 4.0;
            extra = T * (ring * 0.22 + dog * 0.3) * ice;
        }
    }
    alpha = clamp(alpha / mix(1.0, slant, 0.35), 0.0, k == 0 ? 0.96 : 0.8);
    // From orbit the layers melt into the main one.
    vec3 light = T * day * (forward * shade * max(mu * 0.6 + 0.4, 0.0) / PI) + skyAmbient(length(pw), mu) * 0.8;
    return vec4((uCloudColor * light) * alpha + extra, alpha);
}
