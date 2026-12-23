// The shape of the volumetric clouds: density at a point from the weather map and
// tileable noise. Shared by the ray march, and by the map of their shadows.
#ifndef CLOUD_SHAPE_GLSL
#define CLOUD_SHAPE_GLSL

uniform samplerCube uWeather;
uniform sampler3D uCloudNoise;
uniform float uCloudR;        // cloud base radius over low ground
uniform float uCloudThick;
uniform samplerCube uElevCube; // ground level for the weather (m)
uniform float uWeatherTexelM; // weather map texel size on the ground (m)

#include "planet/orography.glsl"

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

// The weather at a direction, with what the land around the camera makes of it.
vec4 weatherAt(vec3 dirB) {
    vec4 W = textureLod(uWeather, dirB, max(log2(gFoot / uWeatherTexelM), 0.0));
    return uOroOn == 1 ? oroWeather(W, oroAt(dirB)) : W;
}

vec4 gW = vec4(0.0);  // weather and cloud base at the last density sample
float gBase = 0.0;

// How high clouds of a type reach, as a fraction of the layer: stratus a few
// hundred metres, stratocumulus a kilometre, cumulus two or three, towering
// cumulus five or six, cumulonimbus all the way to the anvil.
float cloudTop(float type) {
    return 0.055 + 0.06 * smoothstep(0.0, 0.25, type) + 0.16 * smoothstep(0.28, 0.55, type) + 0.3 * smoothstep(0.55, 0.78, type) +
           0.425 * smoothstep(0.78, 0.97, type);
}

float gClear = 0.0; // 1: no cloud anywhere near the last sample (clear weather, or above the tops)

// Cloud density 0..1 at a body-frame point, for given weather and base there;
// detail 0..1 erodes the edges.
float cloudShape(vec3 pb, float r, vec4 W, float baseR, float detail) {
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
            vec4 nv = textureLod(uCloudNoise, (pb / r * uCloudR + gWind + uEvo[2]) / 43000.0 + 0.43, max(log2(gFoot / 336.0), 0.0));
            gVig = mix(1.0, smoothstep(0.25, 0.72, nv.b * 0.55 + nv.a * 0.45), heapy);
        }
        top *= mix(1.0, 0.6 + 0.6 * gVig, heapy);
        cov *= mix(1.0, 0.74 + 0.34 * gVig, heapy);
    }
    // Rain clouds without thunder (nimbostratus) are deep grey sheets.
    top += 0.22 * smoothstep(0.2, 0.7, W.b) * (1.0 - smoothstep(0.4, 0.7, type));
    float tower = smoothstep(0.8, 0.97, type); // cumulonimbus: with an anvil
    if (hf > top + 0.02 && tower <= 0.0) return 0.0;
    gClear = 0.0;
    float prof = smoothstep(0.0, 0.018 + 0.012 * type, hf) * (1.0 - smoothstep(top * mix(0.5, 0.8, type), top, hf));
    // Perlin-Worley: value fbm carved by Worley fbm; roughly uniform over 0..1,
    // so cover maps to about the same cloud fraction.
    // Two incommensurate tilings (16 and 43 km) so the repetition never lines up.
    // Compressed vertically: billows stack up the sides of a cloud instead of
    // being drawn out into walls.
    vec3 pn = pb + gWind + pb / r * alt * 1.3;
    vec4 n = textureLod(uCloudNoise, (pn + uEvo[0]) / 16000.0, max(log2(gFoot / 125.0), 0.0));
    vec4 n2 = textureLod(uCloudNoise, (pn + uEvo[1]) / 43000.0 + vec3(0.37, 0.71, 0.13), max(log2(gFoot / 336.0), 0.0));
    float wfbm = n.g * mix(0.625, 0.5, heapy) + n.b * mix(0.25, 0.29, heapy) + n.a * mix(0.125, 0.21, heapy);
    float shape = clamp(n.r * wfbm * 2.0, 0.0, 1.0);
    float shape2 = clamp(n2.r * (n2.g * 0.625 + n2.b * 0.25 + n2.a * 0.125) * 2.0, 0.0, 1.0);
    shape = clamp(shape * 0.6 + shape2 * 0.55 - 0.08, 0.0, 1.0);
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
    float d = clamp(remap(base, 1.0 - covH, 1.0, 0.0, 1.0), 0.0, 1.0);
    if (d > 0.0 && detail > 0.0) {
        // Erode the normalised shape (only its edges), before the density scale,
        // so thin fair-weather clouds keep their cores up close.
        // (Scales divide the 688 km drift wrap, so the wrap is seamless.)
        float crisp = smoothstep(0.16, 0.4, type); // heaps have hard edges, sheets soft ones
        vec3 pd = pn + uEvo[3];
        vec4 dn = textureLod(uCloudNoise, pd / 2000.0, max(log2(gFoot / 16.0), 0.0));
        float e = dn.g * 0.55 + dn.b * 0.27 + dn.a * 0.18;
        if (gFoot < 40.0) { // cauliflower on the cauliflower, closer and closer up
            vec4 dn2 = textureLod(uCloudNoise, pd / 500.0, max(log2(gFoot / 4.0), 0.0));
            e = mix(e, e * 0.62 + (dn2.g * 0.6 + dn2.b * 0.4) * 0.38, 1.0 - smoothstep(12.0, 40.0, gFoot));
            if (gFoot < 7.0) {
                vec4 dn3 = textureLod(uCloudNoise, pd / 125.0, max(log2(gFoot), 0.0));
                e += (dn3.g * 0.65 + dn3.b * 0.35 - 0.5) * 0.2 * (1.0 - smoothstep(2.5, 7.0, gFoot));
            }
        }
        // Wispy bases and fading clouds, billowy tops.
        // (Billows are the pattern itself, wisps its inverse; half of each would be
        // nothing at all, so the change from one to the other is quick.)
        float frayed = max(1.0 - smoothstep(0.03, 0.12, up01), 0.8 * smoothstep(0.42, 0.2, gVig) * crisp);
        e = mix(e, 1.0 - e, smoothstep(0.35, 0.65, frayed));
        d = clamp(remap(d, clamp((e - 0.5) * 1.35 + 0.5, 0.0, 1.0) * mix(0.4, mix(0.85, 0.66, gVig), crisp) * detail, 1.0, 0.0, 1.0), 0.0, 1.0);
        // Dry air mixes in at the edges: outside, a torn veil one can see through; the
        // dense heart starts farther in, soon in a growing cloud, late or never in a
        // fading one.
        float heart = smoothstep(mix(0.34, 0.07, gVig), mix(0.95, 0.42, gVig), d);
        float veil = d * (0.1 + 0.45 * d);
        d = mix(d, veil + heart * (1.0 - veil), crisp * detail);
    }
    // The water in a heap grows with height above its base; fading ones hold little.
    d *= mix(1.0, mix(0.28, 1.0, smoothstep(0.0, 0.5, up01)) * mix(0.3, 1.0, gVig), heapy);
    return d * (0.5 + 0.5 * cov);
}

float cloudDensity(vec3 pb, float r, float detail) {
    gBase = cloudBase(pb / r);
    float hf = (r - gBase) / uCloudThick;
    if (hf <= 0.0 || hf >= 1.0) {
        gW = vec4(0.0);
        gClear = 0.0;
        return 0.0;
    }
    gW = weatherAt(pb / r);
    gRain = gW.b;
    return cloudShape(pb, r, gW, gBase, detail);
}

#endif
