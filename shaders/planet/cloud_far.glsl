// The main clouds from afar. Where the volume (clouds_volume.frag) gives way to a sheet, that has
// to show the same clouds in the same places, so it is made of the same patterns as they are
// (cloud_shape.glsl), looked at in two heights along the ray.
//
// A pattern is blurred with distance, and a limit set in a blurred pattern cuts off all of it or
// nothing: clouds would vanish on the way up, or close to a deck. So the limit is softened by just
// as much as the blur has taken from the pattern: what cannot be told apart any more
// stays as the haze it is on average. The numbers are fitted to columns through the volume, for
// every cover and type, and hold within a few hundredths from a hundred metres to a hundred
// kilometres to the pixel.
//
// For the atmosphere pass: uses its uniforms (haze.glsl, high_clouds.glsl).
#include "planet/cloud_type.glsl"
#include "planet/noise_blur.glsl"
#include "planet/cloud_banks.glsl"

#ifndef CLOUD_SHAPE_GLSL
uniform vec3 uEvo[4]; // see cloud_shape.glsl
#else
#define uHighDrift gWind
#endif

// Cover and type as they are drawn close by: thunderstorms stand there one by one (storm.glsl),
// with lesser clouds around.
vec2 farKind(vec4 W) { return vec2(cloudClosed(min(W.r + 0.12 * smoothstep(0.75, 0.95, W.g), 1.0)), min(W.g, 0.72)); }

// The patterns repeat every 43 km: by the time that is a few dozen pixels they have to be gone, or
// they show as a mesh. Others as coarse, which repeat much farther apart, take over.
float cloudKept(float foot, float type) { return 1.0 - smoothstep(350.0, 1700.0, foot * (1.0 + smallHeaps(type))); }

// The body of the clouds, as in plainCloud(); pn: place in the pattern. In y: how much of its ups
// and downs (their standard deviation) a pixel of foot metres blurs away.
vec2 farShape(vec3 pn, float type, float foot) {
    float kept = cloudKept(foot, type), size = 1.0 + smallHeaps(type);
    vec2 coarse = vec2(0.52, 0.2);
    if (kept < 1.0) {
        const vec3 w = vec3(0.8, 0.9, 0.6);
        coarse = vec2(0.52 + dot(w, vec3(hcNoise(pn, 344000.0, foot), hcNoiseG(pn, 172000.0, foot), hcNoise(pn.yzx, 86000.0, foot)) - 0.5),
                      length(w * vec3(hcLost(344000.0, foot), hcLost(172000.0, foot), hcLost(86000.0, foot))));
        if (kept <= 0.0) return coarse;
    }
    float heapy = smoothstep(0.2, 0.36, type), sheet = 1.0 - heapy;
    vec4 n = sized(pn + uEvo[0], 16000.0, vec3(0.0), 125.0, foot, smallHeaps(type));
    vec4 n2 = sized(pn + uEvo[1], 43000.0, vec3(0.37, 0.71, 0.13), 336.0, foot, smallHeaps(type));
    float w = n.g * mix(0.625, 0.5, heapy) + n.b * mix(0.25, 0.29, heapy) + n.a * mix(0.125, 0.21, heapy);
    float s = clamp(clamp(n.r * w * 2.0, 0.0, 1.0) * 0.6 + clamp(n2.r * (n2.g * 0.625 + n2.b * 0.25 + n2.a * 0.125) * 2.0, 0.0, 1.0) * 0.55 - 0.08, 0.0, mix(1.0, 1.4, sheet));
    float sc = smoothstep(0.06, 0.14, type) * (1.0 - smoothstep(0.3, 0.42, type));
    if (sc > 0.0) {
        float cells = patterned(pn + uEvo[1], 8000.0, vec3(0.19), max(log2(foot / 62.0), 0.0)).g;
        s = mix(s, clamp(s * 0.45 + cells * 0.75 - 0.1, 0.0, 1.0), sc);
    }
    return mix(coarse, vec2(s, mix(0.228 * (1.0 - exp(-foot * size / 2300.0)), 0.199 * (1.0 - exp(-foot / 650.0)), sc)), kept);
}

// Light that has gone into a cloud comes out again only if there is enough of it to turn it round: what is thin is dim,
// the thickest places shine. thick: how far the pattern is above its limit; top: how high the clouds reach (m).
float cloudShine(float thick, float top, float vig, float heapy, float lost, float folds) {
    float tau = exp(2.6 * folds) * top * mix(0.016, 0.022, heapy) * mix(0.3, 1.0, vig) * mix(clamp(0.06 + 1.5 * thick, 0.03, 1.0), clamp(0.2 + 0.9 * thick, 0.1, 1.0), lost);
    return (0.1 + 2.4 * tau / (9.0 + tau)) * clamp(1.0 + 1.1 * folds, 0.5, 1.3);
}
// Very thin cloud is not dark: one sees through it. How much of it is there to be seen, and how bright that is.
float shineOpaque(float shine) { return smoothstep(0.05, 0.75, shine); }
float shineLight(float shine) { return max(shine, 0.62); }
float gShine = 1.0; // of the clouds farClouds() has looked at last
// A deck is not of one thickness over hundreds of kilometres: it has long folds, and cells of some ten to forty
// kilometres in which the air turns over, bright in the middle and thin along their seams. Around 0.
float deckFolds(vec3 p, float foot) {
    vec3 q = p + gWarp * 0.9;
    vec4 a = textureLod(uCloudNoise, q / 344000.0 + 0.23, max(log2(foot / 2688.0), 0.0)), b = textureLod(uCloudNoise, q.yzx / 172000.0 + 0.61, max(log2(foot / 1344.0), 0.0));
    // (Gone before one can see that they repeat.)
    float cells = (a.b - 0.5) * 0.65 * (1.0 - smoothstep(4500.0, 13000.0, foot)) + ((b.b - 0.5) * 0.5 + (b.a - 0.5) * 0.3) * (1.0 - smoothstep(2300.0, 6500.0, foot));
    return cells + (hcNoise(q * vec3(1.0, 1.0, 2.0), 688000.0, foot) - 0.5) * 0.7 + (hcNoiseG(q * vec3(1.0, 1.0, 2.0), 344000.0, foot) - 0.5) * 0.5;
}

// How much the clouds hide where a ray (rdB) crosses their layer at pb; base: radius of their
// undersides there. Body frame.
bool gRough = false; // look at one height only, and at nothing but what is hidden (for shadows)
float farClouds(vec3 pb, vec3 rdB, float base, vec4 W, float foot) {
    if (W.r < 0.02) return 0.0;
    cloudBanks(normalize(pb) * uCloudR, uHighDrift, foot, W);
    vec2 k = farKind(W);
    float cov = k.x, type = k.y;
    if (cov < 0.03) return 0.0;
    float heapy = smoothstep(0.2, 0.36, type), sheet = 1.0 - heapy, sc = smoothstep(0.06, 0.14, type) * (1.0 - smoothstep(0.3, 0.42, type));
    float r = length(pb), top = cloudTop(type) * uCloudThick;
    vec3 up = pb / r;
    float vig = 1.0;
    if (heapy > 0.0) {
        vec4 nv = patterned(up * uCloudR + uHighDrift + gWarp + uEvo[2], 43000.0, vec3(0.43), max(log2(foot / 336.0), 0.0));
        vig = mix(1.0, smoothstep(0.25, 0.72, nv.b * 0.55 + nv.a * 0.45), heapy);
    }
    float mu = dot(rdB, up);
    mu = (mu < 0.0 ? -1.0 : 1.0) * max(abs(mu), 0.15);
    float s = 0.0, blur = 0.0;
    for (int i = gRough ? 1 : 0; i < 2; i++) {
        float a = top * (gRough ? 0.45 : i == 0 ? 0.3 : 0.65);
        vec2 f = farShape(pb + rdB * ((base + a - r) / mu) + uHighDrift + gWarp + up * a * 1.3, type, foot);
        s = max(s, f.x);
        blur = f.y;
    }
    float c = cov * mix(1.0, 0.74 + 0.34 * vig, heapy);
    float span = max(c, 0.4 * sheet), edge = mix(mix(0.589, 0.226, vig), 0.347, sheet);
    float lost = min(blur * 4.6, 1.0);
    // (The higher of two places is higher than either, on average, once they are told apart no more.)
    s += 0.5 * blur * clamp(top * 5.4e-4 * (1.0 + sc), 0.0, 1.0);
    float soft = sqrt(0.0104 * span * span + blur * blur + 0.0144 * cov * cov * heapy * lost * lost);
    // (From far out an edge is no line: the small stuff around it blurs it.)
    soft *= 1.0 + 0.8 * (1.0 - cloudKept(foot, type));
    float thick = s - (1.0 - c + (edge + 0.05) * span);
    if (!gRough) gShine = cloudShine(thick, top, vig, heapy, lost, thick > -0.2 ? deckFolds(up * uCloudR + uHighDrift, foot) : 0.0);
    return smoothstep(-1.0, 1.0, thick / (soft * 1.9));
}
