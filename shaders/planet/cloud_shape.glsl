// The shape of the volumetric clouds: density at a point from the weather map and
// tileable noise. Shared by the ray march, and by the map of their shadows.
#ifndef CLOUD_SHAPE_GLSL
#define CLOUD_SHAPE_GLSL

uniform samplerCube uWeather;
uniform samplerCube uWeatherNext; // the map after it, and how far now lies between them
uniform float uWeatherMix;
uniform sampler3D uCloudNoise;
uniform float uCloudR;        // cloud base radius over low ground
uniform float uCloudThick;
uniform samplerCube uElevCube; // ground level for the weather (m)
uniform float uWeatherTexelM; // weather map texel size on the ground (m)

#include "planet/cloud_type.glsl"
#include "planet/cloud_banks.glsl"
#include "planet/orography.glsl"
#include "planet/storm.glsl"

float remap(float v, float lo, float hi, float nlo, float nhi) {
    return nlo + (v - lo) / max(hi - lo, 1e-5) * (nhi - nlo);
}

vec3 gWind = vec3(0.0);
// How far the patterns that make up a cloud have moved against each other (m,
// wrapped like the wind drift): as they slide, clouds form where they agree,
// change shape, and dissolve where they part. 0, 1: the bodies; 2: how lively
// they are; 3: the billows on them, which well upwards.
uniform vec3 uEvo[4];
float gVig = 1.0;  // 0 fading .. 1 growing, at the last sample
bool gKeepVig = false; // take it from the last sample (steps towards the sun)
float gFoot = 1.0; // pixel footprint (m) at the current sample
float gRain = 0.0; // precipitation at the last density sample

// Cloud base above a direction: the set height, or ~700 m above high ground.
float cloudBase(vec3 dirB) {
    return uCloudR + max(textureLod(uElevCube, dirB, 0.0).r + 700.0 - (uCloudR - uAtmR), 0.0);
}

// No thunderstorm within some kilometres of the last place weatherAt() looked at: no need to
// look for one at every step.
bool gNoStorm = false;

// The weather at a direction, with what the land around the camera makes of it.
vec4 weatherAt(vec3 dirB) {
    float lod = max(log2(gFoot / uWeatherTexelM), 0.0);
    vec4 W = textureLod(uWeather, dirB, lod);
    if (uWeatherMix > 0.0) W = mix(W, textureLod(uWeatherNext, dirB, lod), uWeatherMix);
    cloudBanks(dirB * uCloudR + gWind, gFoot, W);
    if (uOroOn == 1) W = oroWeather(W, oroAt(dirB));
    if (uStormOn == 1) {
        float w;
        vec4 S = stormAt(dirB, w);
        gNoStorm = S.r < -2.2 && S.b < 0.002;
        W = stormWeather(W, S, w);
    }
    W.r = cloudClosed(W.r);
    return W;
}

vec4 gW = vec4(0.0);  // weather and cloud base at the last density sample
float gBase = 0.0;

float gWorn = 0.0;  // 0..1: how much of the billows' work is done on average instead of one by one (far away)
float gClear = 0.0; // 1: no cloud anywhere near the last sample (clear weather, or above the tops)

// Carves the billows and wisps into the edge of a cloud of density d (the
// normalised shape, before the density scale, so thin clouds keep their cores).
// pd: where in the pattern; crisp: heaps 1, sheets 0; up01: height in the cloud.
// (Scales divide the 688 km drift wrap, so the wrap is seamless.)
float carve(float d, vec3 pd, float crisp, float up01, float vig, float detail) {
    // (What the billows take from a cloud they take from far away as well: without that, clouds
    // would grow together with distance.)
    float all = min(detail + gWorn, 1.0), one = detail / max(all, 1e-3);
    detail = all;
    float most = mix(0.7, mix(0.85, 0.66, vig), crisp) * detail; // the most the noise can take away
    vec2 heartAt = vec2(mix(0.34, 0.07, vig), mix(0.95, 0.42, vig));
    // Where even that leaves the heart of the cloud, there is no need to look at the noise.
    bool hard = crisp * detail > 0.999;
    if (hard && d >= most + (1.0 - most) * heartAt.y) return 1.0;
    // Wispy bases and fading clouds, billowy tops.
    // (Billows are the pattern itself, wisps its inverse; half of each would be
    // nothing at all, so the change from one to the other is quick.)
    float frayed = smoothstep(0.35, 0.65, max(1.0 - smoothstep(0.03, 0.12, up01), 0.8 * smoothstep(0.42, 0.2, vig) * crisp));
    float e = 0.49;
    if (one > 0.0) {
        vec4 dn = textureLod(uCloudNoise, pd / 2000.0, max(log2(gFoot / 16.0), 0.0));
        e = mix(e, dn.g * 0.55 + dn.b * 0.27 + dn.a * 0.18, one);
    }
    if (gFoot < 40.0) { // cauliflower on the cauliflower, closer and closer up
        float k2 = 0.38 * (1.0 - smoothstep(12.0, 40.0, gFoot)), k3 = 0.2 * (1.0 - smoothstep(2.5, 7.0, gFoot));
        // The finer noise is only worth looking at where it can make a difference: not where
        // the cloud is gone whatever it says, nor deep inside.
        vec2 lim = vec2(e * (1.0 - k2), e * (1.0 - k2) + k2) + vec2(-0.5, 0.5) * k3;
        lim = mix(lim, 1.0 - lim, frayed);
        lim = clamp((vec2(min(lim.x, lim.y), max(lim.x, lim.y)) - 0.5) * 1.35 + 0.5, 0.0, 1.0) * most;
        if (d <= lim.x) return 0.0;
        if (hard && d >= lim.y + (1.0 - lim.y) * heartAt.y) return 1.0;
        vec4 dn2 = textureLod(uCloudNoise, pd / 500.0, max(log2(gFoot / 4.0), 0.0));
        e = e * (1.0 - k2) + (dn2.g * 0.6 + dn2.b * 0.4) * k2;
        if (k3 > 0.0) {
            vec4 dn3 = textureLod(uCloudNoise, pd / 125.0, max(log2(gFoot), 0.0));
            e += (dn3.g * 0.65 + dn3.b * 0.35 - 0.5) * k3;
        }
    }
    e = mix(e, 1.0 - e, frayed);
    float bite = clamp((e - 0.5) * 1.35 + 0.5, 0.0, 1.0) * most, x = d - bite;
    // (On average, some is left of clouds that the average billow would eat up.)
    float some = mix(0.02, 0.07, crisp) * (1.0 - one);
    d = clamp(0.5 * (x + sqrt(x * x + 4.0 * some * some)) / (1.0 - bite), 0.0, 1.0) * mix(smoothstep(0.0, 0.12, d), 1.0, one);
    // Dry air mixes in at the edges: outside, a torn veil one can see through; the
    // dense heart starts farther in, soon in a growing cloud, late or never in a
    // fading one.
    float heart = smoothstep(heartAt.x, heartAt.y, d);
    float veil = d * (0.1 + 0.45 * d);
    return mix(d, veil + heart * (1.0 - veil), crisp * detail);
}

// Cloud density 0..1 at a body-frame point, for given weather and base there;
// detail 0..1 erodes the edges.
float plainCloud(vec3 pb, float r, vec4 W, float baseR, float detail) {
    float alt = r - baseR;
    float hf = alt / uCloudThick;
    if (hf <= 0.0 || hf >= 1.0) return 0.0;
    float cov = W.r;
    gClear = 1.0;
    if (cov < 0.03) return 0.0;
    float type = W.g;
    float top = cloudTop(type);
    // Every heap has its own life of some twenty minutes: it wells up, stands dense
    // and hard-edged, then thins, frays and is gone.
    float heapy = smoothstep(0.2, 0.36, type) * (1.0 - smoothstep(0.86, 0.97, type));
    if (heapy <= 0.0) gVig = 1.0;
    else {
        if (hf > top * 1.25 + 0.02) return 0.0;
        if (!gKeepVig) {
            vec4 nv = textureLod(uCloudNoise, (pb / r * uCloudR + gWind + gWarp + uEvo[2]) / 43000.0 + 0.43, max(log2(gFoot / 336.0), 0.0));
            gVig = mix(1.0, smoothstep(0.25, 0.72, nv.b * 0.55 + nv.a * 0.45), heapy);
        }
        top *= mix(1.0, 0.6 + 0.6 * gVig, heapy);
        cov *= mix(1.0, 0.74 + 0.34 * gVig, heapy);
    }
    // Rain clouds without thunder (nimbostratus) are deep grey sheets.
    top += 0.22 * smoothstep(0.2, 0.7, W.b) * (1.0 - smoothstep(0.4, 0.7, type));
    float tower = smoothstep(0.8, 0.97, type); // cumulonimbus: with an anvil
    // Sheets have lumpy tops (seen from above, a level one is a sheet of paper).
    float sheet = 1.0 - smoothstep(0.2, 0.36, type);
    if (hf > top * (1.0 + 0.45 * sheet) + 0.02 && tower <= 0.0) return 0.0;
    gClear = 0.0;
    vec3 pn = pb + gWind + gWarp + pb / r * alt * 1.3;
    vec4 n = textureLod(uCloudNoise, (pn + uEvo[0]) / 16000.0, max(log2(gFoot / 125.0), 0.0));
    if (sheet > 0.0) top *= 1.0 + sheet * clamp((n.g * 0.5 + n.b * 0.3 + n.a * 0.2 - 0.5) * 1.8, -0.5, 0.45);
    float prof = smoothstep(0.0, 0.018 + 0.012 * type, hf) * (1.0 - smoothstep(top * mix(0.5, 0.8, type), top, hf));
    // Perlin-Worley: value fbm carved by Worley fbm; roughly uniform over 0..1,
    // so cover maps to about the same cloud fraction.
    // Two incommensurate tilings (16 and 43 km) so the repetition never lines up.
    // Compressed vertically: billows stack up the sides of a cloud instead of
    // being drawn out into walls.
    vec4 n2 = textureLod(uCloudNoise, (pn + uEvo[1]) / 43000.0 + vec3(0.37, 0.71, 0.13), max(log2(gFoot / 336.0), 0.0));
    float wfbm = n.g * mix(0.625, 0.5, heapy) + n.b * mix(0.25, 0.29, heapy) + n.a * mix(0.125, 0.21, heapy);
    float shape = clamp(n.r * wfbm * 2.0, 0.0, 1.0);
    float shape2 = clamp(n2.r * (n2.g * 0.625 + n2.b * 0.25 + n2.a * 0.125) * 2.0, 0.0, 1.0);
    shape = clamp(shape * 0.6 + shape2 * 0.55 - 0.08, 0.0, mix(1.0, 1.4, sheet));
    // (In sheets the thickest places stay below 1: cut off there, they would be solid
    // patches with smooth outlines wherever there is any cloud at all.)
    if (sheet > 0.0 && shape > 0.65) shape = mix(min(shape, 1.0), 1.0 - 0.35 * exp((0.65 - shape) / 0.35), sheet);
    // Stratocumulus: the sheet breaks up into rounded cells a couple of km across.
    float sc = smoothstep(0.06, 0.14, type) * (1.0 - smoothstep(0.3, 0.42, type));
    if (sc > 0.0) {
        float cells = textureLod(uCloudNoise, (pn + uEvo[1]) / 8000.0 + 0.19, max(log2(gFoot / 62.0), 0.0)).g;
        shape = mix(shape, clamp(shape * 0.45 + cells * 0.75 - 0.1, 0.0, 1.0), sc);
    }
    float base = shape * prof;
    if (tower > 0.0) {
        // The anvil: the storm's top flattens against the stratosphere and spreads
        // far beyond the towers, with pouches (mammatus) hanging from its underside.
        float under = 0.76 - 0.05 * (n.g - 0.4) * 2.0;
        base = max(base, tower * smoothstep(under - 0.02, under + 0.07, hf) * (1.0 - smoothstep(0.9, 0.99, hf)) * (0.42 + 0.4 * n2.r));
    }
    if (base <= 0.0) return 0.0;
    // Heaped clouds narrow towards their tops: flat bases, domed crowns. Sheets
    // and anvils do not.
    float heap = smoothstep(0.25, 0.45, type) * (1.0 - tower);
    float up01 = clamp(hf / top, 0.0, 1.0);
    float covH = cov * (1.0 - 0.55 * heap * up01 * up01 * up01 * up01 - 0.1 * heap * up01);
    // (Little cover in sheets means thin ones.)
    float d = clamp((base - 1.0 + covH) / max(covH, 0.4 * sheet), 0.0, 1.0);
    if (d > 0.0 && detail + gWorn > 0.0) d = carve(d, pn + uEvo[3], smoothstep(0.16, 0.4, type), up01, gVig, detail); // heaps have hard edges, sheets soft ones
    // The water in a heap grows with height above its base; fading ones hold little.
    d *= mix(1.0, mix(0.28, 1.0, smoothstep(0.0, 0.5, up01)) * mix(0.3, 1.0, gVig), heapy);
    return d * (0.5 + 0.5 * cov);
}

// The same with the thunderstorms.
float gStorm = 0.0; // up to 1 inside or under one, at the last sample (light has far to come)
float cloudShape(vec3 pb, float r, vec4 W, float baseR, float detail) {
    gStorm = 0.0;
    float dS = 0.0, alt = r - baseR, hf = alt / uCloudThick;
    bool near = false;
    if (uStormOn == 1 && !gNoStorm && hf > 0.0 && hf < 1.0) {
        float w;
        vec4 S = stormAt(pb / r, w);
        near = S.r > -1.3 || S.b > 0.01;
        if (near) gStorm = max(smoothstep(-1.2, -0.1, S.r), smoothstep(0.02, 0.4, S.b));
        // (Between base and anvil, away from the tower, there is nothing of it.)
        if (near && hf < S.g * 1.15 && (S.r > -1.3 || hf > S.g * 0.72)) {
            // Everything in it wells upwards, several metres a second.
            vec3 pn = pb + gWind + pb / r * alt * 0.25;
            vec4 n = textureLod(uCloudNoise, (pn + uEvo[3] * 2.0) / 16000.0, max(log2(gFoot / 125.0), 0.0));
            vec4 n2 = textureLod(uCloudNoise, (pn + uEvo[1]) / 43000.0 + vec3(0.37, 0.71, 0.13), max(log2(gFoot / 336.0), 0.0));
            float fibre = 0.5;
            if (S.b > 0.01 && hf > S.g * 0.72) { // streaks combed out along the wind
                vec3 pf = pn - uStormAlong * dot(pn, uStormAlong) * 0.875;
                vec4 nf = textureLod(uCloudNoise, pf / 16000.0, max(log2(gFoot / 125.0), 0.0));
                fibre = nf.g * 0.35 + nf.b * 0.35 + nf.a * 0.3;
            }
            vec2 t = stormShape(S, hf, n, n2, clamp(n.g * 0.3 + n.b * 0.4 + n.a * 0.3, 0.0, 1.0), fibre);
            float up01 = clamp(hf / S.g, 0.0, 1.0);
            if (detail > 0.0) {
                // (Deep inside there is no edge to carve.)
                if (t.x > 0.0 && t.x < 0.98) t.x = carve(t.x, pn + uEvo[3] * 3.0, 1.0, max(up01, 0.13 * smoothstep(0.0, 0.03, up01)), 1.0, detail);
                // The anvil is ice, not billows: brushed out by the wind, wisps at its rim.
                if (t.y > 0.0) t.y = carve(t.y, pn, 0.0, 0.05, 1.0, detail * 0.6);
            }
            dS = max(t.x, t.y * 0.14);
            if (dS > 0.5) {
                gClear = 0.0;
                return dS; // nothing a lesser cloud could add
            }
        }
    }
    float d = plainCloud(pb, r, W, baseR, detail);
    if (near) gClear = 0.0;
    return max(d, dS);
}

bool gLooked = false; // the last sample was within the layer, and gW is the weather there
float cloudDensity(vec3 pb, float r, float detail) {
    gBase = cloudBase(pb / r);
    float hf = (r - gBase) / uCloudThick;
    gLooked = hf > 0.0 && hf < 1.0;
    if (!gLooked) {
        gW = vec4(0.0);
        gClear = 0.0;
        return 0.0;
    }
    gW = weatherAt(pb / r);
    gRain = gW.b;
    return cloudShape(pb, r, gW, gBase, detail);
}

#endif
