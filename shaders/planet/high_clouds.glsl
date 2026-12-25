// The clouds above the main layer. From afar each is a sheet, drawn where the ray crosses its
// height (highCloud(), in the atmosphere pass); close by it is a volume that stands on the very
// same pattern (high_volume.glsl). Middle: altostratus sheets, altocumulus in rows of tufts,
// and lens clouds standing over windy mountains. High: ice clouds, as streaks (cirrus), a
// veil that puts a halo round the sun (cirrostratus) or fine ripples (cirrocumulus).
uniform samplerCube uHigh;   // r high amount, g its kind, b middle amount, a its kind
uniform samplerCube uHighNext; // the map after it (see cloudsAt in haze.glsl)
uniform int uHasHigh;
uniform vec2 uHighR;         // radii of the middle and high layers (m)
uniform float uWindStrong;   // 0..1: enough wind over the mountains for standing waves
uniform vec3 uHighWind[2];   // how far the wind up there has carried each layer (body frame, m, wrapped at 688 km)
// They live by moving up through their patterns: what is a slice of a cell grows, shrinks and is
// gone, while others come up beside it. 0: the single heaps of the middle layer, some twenty minutes;
// 1: the banks they lie in, hours; 2: ripples and fibres of ice, ten minutes to an hour or two.
uniform vec3 uHighEvo[3];
#ifndef CLOUD_SHAPE_GLSL
uniform sampler3D uCloudNoise; // b: round cells, 8 to a tile, 1 in their middles (cloud_noise.comp)
#endif
uniform vec2 uHighNear;      // 0..1: the camera is close to the middle, the high layer: they are volumes there

// How much of the layer k is a volume so far away (m).
const float HIGH_FAR = 24000.0;
float highVolume(int k, float t) { return uHighNear[k] * (1.0 - smoothstep(13000.0, HIGH_FAR, t)); }
#include "planet/orography.glsl"
#include "planet/storm.glsl"

#include "planet/noise_blur.glsl"

// Small heaps side by side, about `pitch` metres apart, lined up in rolls across the
// (mostly east-west) wind: how thick the cloud is at a point, 0..1. Where the layer
// is weak (fill near 0) only the middles of the strongest heaps are left, small and
// thin, so that a patch dissolves towards its edge; where it is strong they nearly
// touch, with thin lanes between them. Never a sheet with holes in it. `soft` is how
// gently a heap thins out towards its rim.
// All periods here must divide the 688 km at which the drift wraps (p jumps by that much
// along an axis), the stretched axis included, or the whole sky changes at once.
const float DRIFT_WRAP = 688000.0;
float heapsLost(float pitch, float foot) { return min(0.24 * max(log2(foot * 16.0 / pitch), 0.0), 1.0); } // 0..1: of the single heaps
float heaps(vec3 p, float pitch, float fill, float soft, float foot) {
    if (fill <= 0.0) return 0.0;
    vec3 q = p * vec3(1.0, 1.0, 0.8);
    float tiles = 5.0 * floor(DRIFT_WRAP / (pitch * 8.0 * 5.0) + 0.5);              // (of 5: so 0.8 of it is whole, too)
    float bend = DRIFT_WRAP / floor(DRIFT_WRAP / (pitch * 90.0) + 0.5);
    float roll = DRIFT_WRAP / (25.0 * max(floor(DRIFT_WRAP / (pitch * 38.0 * 25.0) + 0.5), 1.0)); // (of 25: 0.24 of it)
    // (Bent a little, so that neither the cells nor their repetition look regular; more
    // would draw the heaps out into slivers. From far away there is nothing of that to see.)
    float gone = heapsLost(pitch, foot);
    if (gone < 1.0) q += (vec3(hcNoise(p, bend, foot), hcNoiseG(p, bend, foot), hcNoise(p.yzx, bend, foot)) - 0.5) * pitch * 1.3;
    float rolls = hcNoise(q * vec3(1.0, 1.0, 0.3), roll, foot) - 0.5;
    float x = fill + rolls * 1.1 * (1.0 - 0.5 * fill), f = clamp(x, 0.0, 1.0), lod = max(log2(foot * 16.0 / pitch), 0.0);
    float cell = gone < 1.0 ? textureLod(uCloudNoise, q * (tiles / DRIFT_WRAP), lod).b : 0.497;
    // (Ragged rims: smaller lumps on them, and smaller ones still.)
    if (gone < 0.6) {
        vec4 n = textureLod(uCloudNoise, q * (tiles * 2.0 / DRIFT_WRAP) + 0.31, lod + 1.0), n2 = textureLod(uCloudNoise, q * (tiles * 8.0 / DRIFT_WRAP), lod + 3.0);
        cell += ((n.b - 0.5) * 0.3 + (n.a - 0.5) * 0.22 + (n2.b - 0.5) * 0.14 + (n2.a - 0.5) * 0.08) * smoothstep(0.6, 0.2, gone);
    }
    float th = mix(0.8, 0.12, f);
    float lostR = 1.1 * (1.0 - 0.5 * fill) * hcLost(roll, foot), lostC = gone * 0.223;
    return hcStep(th, th + soft, cell, sqrt(lostC * lostC + 0.46 * lostR * lostR)) * hcStep(0.0, 0.35, x, lostR);
}

// Where clouds gather, around 0: banks some tens of kilometres across, made of smaller ones down to
// a few (cells of 43, 21, 11, 5 and 3 km, as strong as w and last say). Patches of one size only,
// strewn evenly, look like confetti from above. lost: what a pixel blurs away of it.
float hcBanks(vec3 p, vec4 w, float last, float foot, out float lost) {
    vec4 n = vec4(hcNoise(p, 688000.0, foot), hcNoiseG(p, 344000.0, foot), hcNoise(p.yzx, 172000.0, foot), hcNoise(p, 86000.0, foot)) - 0.5;
    vec4 l = w * vec4(hcLost(688000.0, foot), hcLost(344000.0, foot), hcLost(172000.0, foot), hcLost(86000.0, foot));
    float ll = last * hcLost(43000.0, foot);
    lost = sqrt(dot(l, l) + ll * ll);
    return dot(n, w) + (hcNoiseG(p, 43000.0, foot) - 0.5) * last;
}

// Towards where the weather has none of a kind of cloud, its banks shrink and dissolve. (They would be
// cut off there in the thick of them, along the grid of the weather map.)
float hcFew(float amt) { return 1.0 - smoothstep(0.02, 0.26, amt); }

// How strong the tufted middle cloud is about a point.
float altoFill(vec3 p, float amt, float foot) {
    float lost, banks = hcBanks(p, vec4(1.0, 0.85, 0.65, 0.6), 0.45, foot, lost);
    return hcStep(0.2, 1.0, amt * 0.95 + banks - 1.1 * hcFew(amt), lost);
}
const float ALTO_PITCH = 720.0, ALTO_SOFT = 0.9, CIRRO_PITCH = 270.0, CIRRO_SOFT = 0.85;

// Layer k at a place on its sphere (body frame): how much it hides straight through, and what it is
// made of there.
struct HighLayer {
    float alpha;
    float kind;          // see uHigh
    float fill, tufts;   // how much of it is heaps, and how thick those are here (0..1)
    float lens;          // thickness of a lens cloud (0..1)
    float veil;          // of the ice: how even it lies
    float wS;            // ... and how much of it is in streaks,
    vec3 along;          // which run along here
};

HighLayer highLayer(int k, vec3 pb, float t, float foot, int taps) {
    HighLayer H = HighLayer(0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, vec3(1.0, 0.0, 0.0));
    vec3 up = normalize(pb);
    float wlod = max(log2(t * pxRad() / (uAtmR * 0.00153)), 0.0);
    vec4 W = textureLod(uHigh, up, wlod);
    if (uWeatherMix > 0.0) W = mix(W, textureLod(uHighNext, up, wlod), uWeatherMix);
    if (uStormOn == 1) { // a thunderstorm pierces these layers, and the air that sinks around it clears them
        float w;
        vec4 S = stormAt(up, w);
        W.rb *= (1.0 - smoothstep(-1.5, -0.6, S.r)) * (1.0 - smoothstep(0.0, 0.15, S.b));
    }
    vec3 p = pb + uHighWind[k], pBank = p + uHighEvo[1];
    if (k == 0) {
        float amt = W.b, lens = 0.0;
        H.kind = W.a;
        // Lens clouds: smooth almonds in stacks that stay put in the waves behind
        // mountains, long across the (mostly east-west) wind.
        if (uOroOn == 1 && dot(up, uOroN) > cos(uOroHalf * 1.42)) {
            // Where the land is known (near the camera), the waves of the very ridges there: a lens on every crest,
            // smooth and long across the wind (so the ridges' small shapes are averaged out),
            // thickest in its middle and thinning evenly to its rim.
            if (uWindStrong > 0.05) {
                vec3 e = normalize(cross(vec3(0.0, 0.0, 1.0), up) + vec3(1e-4, 0.0, 0.0)), n = cross(up, e);
                float crest = 0.0, sum = 0.0;
                for (int i = -taps; i <= taps; i++) {
                    float x = float(i) * 3.0 / float(taps), w = exp(-x * x / 5.0);
                    crest += w * oroAt(normalize(up + (n * x * 2000.0 + e * ((i & 1) == 0 ? 900.0 : -900.0)) / uAtmR)).g;
                    sum += w;
                }
                // (Only where the air up there is damp enough; not every crest bears one, and
                // none goes on for more than some kilometres.)
                float part = smoothstep(0.47, 0.72, hcNoise(p * vec3(1.0, 1.0, 0.75), 129000.0, foot)); // (damp layers pass through: a lens swells where one does, and dries up behind it)
                float swell = smoothstep(0.3, 1.0, crest / sum) * part * uWindStrong * smoothstep(0.0, 0.4, amt + 0.1);
                if (swell > 0.02) {
                    // The air flows through them without a swirl: their outlines are clean and smooth, and they are
                    // stacked like plates, one for every damp layer, each smaller than the one below.
                    vec3 s = p * vec3(1.0, 1.0, 0.5);
                    float wavy = (hcNoise(s, 21500.0, foot) - 0.5) * 0.12 + (hcNoiseG(s, 10750.0, foot) - 0.5) * 0.05, x = swell + wavy * smoothstep(0.02, 0.2, swell), w = 0.02 + foot * 1.5e-5;
                    float a = smoothstep(0.07 - w, 0.11 + w, x), b = smoothstep(0.2 - w, 0.25 + w, x + wavy * 1.5), c = smoothstep(0.38 - w, 0.45 + w, x - wavy * 1.5);
                    H.lens = 0.16 * a + 0.16 * b + 0.14 * c + 0.54 * a * smoothstep(0.06, 0.8, x);
                    lens = 1.0 - (1.0 - 0.62 * a) * (1.0 - 0.6 * b) * (1.0 - 0.6 * c);
                }
            }
        }
        if (amt < 0.02 && lens < 0.01) return H;
        float sheet = 0.0, film = 0.0;
        if (H.kind < 0.98 && amt > 0.02) {
            // Altostratus: thicker and thinner in banks, torn where there is little of it.
            float lost, banks = hcBanks(pBank + 9000.0, vec4(0.75, 0.7, 0.5, 0.4), 0.3, foot, lost), much = amt * smoothstep(0.1, 0.6, amt);
            sheet = 0.9 * hcStep(0.3, 1.3, much * 0.95 + 0.14 + banks - 0.9 * hcFew(amt), lost);
            // (Never quite even: long folds, thicker and thinner, with the sun showing through.)
            float folds = hcNoise(pBank * vec3(1.0, 1.0, 0.5), 43000.0, foot) * 0.5 + hcNoiseG(pBank * vec3(1.0, 1.0, 2.0), 86000.0, foot) * 0.6 + hcNoiseG(pBank, 10750.0, foot) * 0.3 - 0.7;
            sheet *= clamp(0.72 + 1.5 * folds, 0.2, 1.0);
        }
        if (H.kind > 0.02 && amt > 0.02) {
            H.fill = altoFill(pBank, amt, foot);
            H.tufts = heaps(p + uHighEvo[0], ALTO_PITCH, H.fill, ALTO_SOFT, foot);
            // (A film of the same cloud hangs between the heaps where they are dense.)
            film = H.fill * H.fill * 0.22;
        }
        H.alpha = max(mix(sheet, film + (0.93 - film) * (1.0 - exp(-mix(4.6 * pow(H.tufts, 0.5), 2.6, heapsLost(ALTO_PITCH, foot)) * H.tufts)), H.kind), lens * 0.92);
    } else {
        float amt = W.r;
        H.kind = W.g;
        if (amt < 0.02) return H;
        // Streaks of falling ice, combed out by the wind shear in a direction that
        // wanders slowly from place to place: noise averaged along it.
        vec3 e = normalize(cross(vec3(0.0, 0.0, 1.0), up) + vec3(1e-4, 0.0, 0.0)), n = cross(up, e);
        float turn = (hcNoise(pBank, 344000.0, foot) - 0.5) * 5.0;
        vec3 s = e * cos(turn) + n * sin(turn);
        H.along = s;
        float lostW, wide = 0.5 + hcBanks(pBank, vec4(0.35, 0.4, 0.35, 0.25), 0.2, foot, lostW), fine = 0.0, hair = 0.0;
        float wS = 1.0 - smoothstep(0.25, 0.55, H.kind), wR = smoothstep(0.62, 0.85, H.kind), wV = 1.0 - max(wS, wR);
        for (int i = -taps; i <= taps && wS > 0.0; i++) {
            float x = float(i) * 3.0 / float(taps);
            // (Hooked ends: the fall line curves.)
            vec3 bend = cross(up, s) * x * x;
            // (Only as far as they can be told apart.)
            fine += foot < 1300.0 ? hcNoise(p + uHighEvo[2] + s * x * 2600.0 + bend * 170.0, 10750.0, foot) : 0.5;
            hair += foot < 330.0 ? hcNoise(p + uHighEvo[2] + s * x * 1100.0 + bend * 60.0, 2687.5, foot) : 0.5;
        }
        fine /= float(2 * taps + 1);
        hair /= float(2 * taps + 1);
        // Fibres (averaging took most of the contrast out) inside ragged patches.
        // (Averaged over seven places, they have a good half of the ups and downs left to lose.)
        float lostF = 0.55 * hcLost(10750.0, foot);
        float fibre = hcStep(0.4, 0.66, 0.5 + (fine - 0.5) * 2.3 + (hair - 0.5) * 1.5, length(vec2(2.3 * lostF, 0.8 * hcLost(2687.5, foot))));
        float patches = hcStep(0.42, 0.95, amt * 0.8 + (wide - 0.5) * 2.2 + (fine - 0.5) * 1.2 - 1.2 * hcFew(amt), length(vec2(2.2 * lostW, 1.2 * lostF)));
        float streaks = patches * (0.12 + 0.88 * fibre);
        // Ripples: tiny heaps in rows, in patches with much clear sky between them.
        float ripples = 0.0;
        if (H.kind > 0.55) {
            float lostB, banks = hcBanks(pBank + 5000.0, vec4(1.4, 1.4, 1.1, 0.9), 0.6, foot, lostB);
            H.fill = hcStep(0.25, 1.15, amt * 0.55 + banks + 0.12 - 1.4 * hcFew(amt), lostB) * wR;
            float film = H.fill * 0.3;
            H.tufts = heaps(p + uHighEvo[2], CIRRO_PITCH, H.fill, CIRRO_SOFT, foot);
            ripples = film + (1.0 - film) * H.tufts;
        }
        H.veil = amt * (0.75 + 0.5 * (wide - 0.5));
        H.wS = wS;
        H.alpha = streaks * 0.62 * wS + ripples * 0.5 * wR + H.veil * 0.34 * wV + H.veil * 0.05;
        H.veil *= wV + 0.25 * wS; // (what bends the light into halos)
    }
    return H;
}

// How much more a layer sends on towards the eye than evenly to all sides.
float highForward(int k, float cosT, float alpha) {
    return k == 0 ? 0.55 + 1.3 * pow(max(cosT, 0.0), 10.0) * (1.0 - 0.6 * alpha) : 0.5 + 2.2 * pow(max(cosT, 0.0), 6.0);
}

#ifdef HAZE_GLSL // (in the atmosphere pass)
// Billows of all sizes, around 0.5. The patterns repeat every so many kilometres: each has to be gone before that is
// so few pixels that it can be made out (it would look like weaving), and coarser ones take its place.
float hcBillows(vec3 q, float foot) {
    const vec4 period = vec4(16000.0, 43000.0, 172000.0, 688000.0);
    vec4 w = 1.0 - smoothstep(period / vec4(64.0, 72.0, 75.0, 1e3), period / vec4(28.0, 27.0, 26.0, 1.0), vec4(foot));
    float sum = 0.0;
    for (int i = 0; i < 4; i++) {
        if (w[i] < 0.02) continue;
        vec3 p = (i & 1) == 0 ? q.yzx : q;
        sum += w[i] * (dot(textureLod(uCloudNoise, p / period[i] + 0.17 * float(i), max(log2(foot * 128.0 / period[i]), 0.0)).gba, vec3(0.34, 0.33, 0.33)) - 0.5);
    }
    return 0.5 + 0.8 * sum / length(w);
}

// Light (for unit sunlight, times opacity) and opacity of layer k where the ray
// crosses it at pw (from the planet's centre, world axes), t metres away.
vec4 highCloud(int k, vec3 pw, float t, vec3 rd) {
    vec3 pb = transpose(uBodyRot) * pw, sb = transpose(uBodyRot) * uSunDir;
    vec3 up = normalize(pb);
    float slant = max(abs(dot(normalize(pw), rd)), 0.06);
    float foot = t * pxRad() * slantBlur(slant);
    HighLayer H = highLayer(k, pb, t, foot, 3);
    float alpha = H.alpha, shade = 1.0;
    if (alpha < 0.002) return vec4(0.0);
    float mu = dot(up, sb), cosT = dot(rd, uSunDir), relief = 0.0;
    if (k == 0 && foot > 40.0) {
        // From afar: swells and lumps of its own, and slopes that face the sun or lie in the shade.
        vec3 q = pb + uHighWind[0] + uHighEvo[1], side = sb - up * mu, o = side / max(length(side), 1e-3) * max(600.0, 1.6 * foot);
        float a = hcBillows(q, foot), b = hcBillows(q + o, foot), far = smoothstep(40.0, 300.0, foot);
        float thin = clamp(alpha * (1.0 + far * (a - 0.5) * 4.5 * (1.2 - alpha)), 0.0, 0.97);
        relief = far * (a - b) * mix(3.4, 1.6, clamp(mu, 0.0, 1.0)) * smoothstep(0.1, 0.6, alpha);
        alpha = thin;
    } else if (k == 1 && foot > 100.0) {
        // Ice is combed out into fibres and plumes at every scale, not only in those too fine to be seen from here.
        vec3 q = pb + uHighWind[1] + uHighEvo[1];
        float a = 0.0, reach = max(1300.0, 1.5 * foot);
        for (int i = -1; i <= 1; i++) a += hcBillows(q + H.along * (float(i) * reach), foot);
        float x = (a / 3.0 - 0.5) * 7.5;
        alpha = clamp(alpha * mix(1.0, clamp(0.85 + x, 0.05, 2.0), smoothstep(100.0, 260.0, foot)), 0.0, 0.85);
        shade = 1.0 + 0.5 * alpha;
    }
    vec3 T = uHasAtm == 1 ? transmittanceToTop(length(pw), mu) : vec3(1.0);
    float day = smoothstep(-0.1, 0.06, mu);
    vec3 extra = vec3(0.0);
    if (k == 0) {
        // Tufts and lenses are lit on the side of the sun.
        vec3 p = pb + uHighWind[0] + uHighEvo[0], side = sb - up * mu;
        vec3 o = side / max(length(side), 1e-3) * ALTO_PITCH * 0.4;
        float toSun = heapsLost(ALTO_PITCH, foot) < 0.95 ? heaps(p + o, ALTO_PITCH, H.fill, ALTO_SOFT, foot) : H.tufts;
        // Bright where the light comes in, grey in the thick of a heap and behind it.
        shade = 1.16 - (0.3 * smoothstep(0.0, 0.7, toSun) * smoothstep(0.0, 0.5, H.tufts) + 0.36 * smoothstep(0.05, 0.75, H.tufts)) * H.kind - 0.12 * alpha;
        // Thick in the middle, bright at the rim, faintly and unevenly layered towards
        // it (in the middle, seen from above, layers would draw a target).
        float lens = smoothstep(0.0, 0.2, H.lens);
        if (lens > 0.01) shade = mix(shade, 1.3 - 0.95 * H.lens + 0.22 * (hcNoise(pb * vec3(1.0, 1.0, 3.0), 43000.0, foot) - 0.5), lens);
    } else {
        // Hexagonal ice crystals bend sunlight by at least 22 degrees: a halo, red
        // inside, and bright spots beside a low sun (flat crystals falling level).
        float ice = H.veil * day;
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
    float forward = highForward(k, cosT, alpha);
    // (What is thick turns more of the light round than what is thin.)
    if (k == 0) shade *= mix(1.0, (0.62 + 1.05 * alpha * alpha) * clamp(1.0 + relief, 0.45, 1.6), smoothstep(40.0, 300.0, foot));
    // (As far as it is not a volume.)
    alpha = clamp(alpha / mix(1.0, slant, 0.35), 0.0, k == 0 ? 0.96 : 0.8) * (uVolClouds == 1 ? 1.0 - highVolume(k, t) : 1.0);
    // From orbit the layers melt into the main one.
    // (What comes through the thick of it is grey, no longer the blue of the sky.)
    vec3 amb = mix(skyAmbient(length(pw), mu) * 0.8, overcastAmbient(length(pw), mu) * 0.75, k == 0 ? H.kind * smoothstep(0.05, 0.6, H.tufts) : 0.0);
    vec3 light = T * day * (forward * shade * max(mu * 0.6 + 0.4, 0.0) / PI) + amb;
    return vec4((uCloudColor * light) * alpha + extra, alpha);
}
#endif
