// Cumulonimbus, from the map of thunderstorms around the camera (storm.comp):
// a broad flat base, a cauliflower column that narrows a little and swells
// again, a dome where the updraught shoots over, and the anvil of ice spreading
// under the ceiling of the weather, thin and fibrous at its rim, with pouches
// (mammatus) hanging from it. Included by cloud_shape.glsl.
#ifndef STORM_GLSL
#define STORM_GLSL

uniform int uStormOn;
uniform sampler2D uStorm;
uniform vec3 uStormN, uStormE1, uStormE2; // centre and axes of the map (body frame)
uniform float uStormHalf;                 // half its width over the planet's radius

const vec4 NO_STORM = vec4(-3.0, 0.7, 0.0, 0.0);

// w: how far the map reaches there.
vec4 stormAt(vec3 dirB, out float w) {
    w = 0.0;
    if (uStormOn == 0) return NO_STORM;
    float c = dot(dirB, uStormN);
    if (c < 0.5) return NO_STORM;
    vec2 q = vec2(dot(dirB, uStormE1), dot(dirB, uStormE2)) / (c * uStormHalf);
    float m = max(abs(q.x), abs(q.y));
    if (m >= 0.99) return NO_STORM;
    w = 1.0 - smoothstep(0.85, 0.97, m);
    return textureLod(uStorm, q * 0.5 + 0.5, 0.0);
}

// The weather W with them: where they are drawn one by one, the map keeps only
// the lesser clouds around them, and showers fall from the storms themselves.
vec4 stormWeather(vec4 W, vec4 S, float w) {
    W.b *= 1.0 - 0.85 * w * smoothstep(0.7, 0.84, W.g);
    W.g = mix(W.g, min(W.g, 0.72), w);
    W.b = max(W.b, S.a);
    return W;
}

uniform vec3 uStormAlong; // where the anvils trail off to (body frame)

// Density before the small billows are carved: x the tower, y the anvil.
// hf: height above the base over the depth of the layer; n, n2: the cloud noise
// at two scales (cloud_shape.glsl); big: its billows, 0..1; fibre: streaks along
// the wind.
vec2 stormShape(vec4 S, float hf, vec4 n, vec4 n2, float big, float fibre) {
    float z = hf / max(S.g, 0.05); // 1 at the top
    if (z >= 1.15) return vec2(0.0);
    vec2 d = vec2(0.0);
    if (S.r > -1.3) {
        // Not one column but turrets of unequal height, the tallest in the middle.
        float zt = z / clamp(0.62 + 0.55 * n2.b + 0.22 * clamp(S.r, 0.0, 1.0), 0.6, 1.12);
        // Radius of the column at this height, over that of the storm.
        float P = mix(0.9, 0.84, smoothstep(0.0, 0.3, z));
        P = mix(P, 0.96, smoothstep(0.35, 0.7, z));
        float dome = clamp((zt - 0.55) / 0.5, 0.0, 1.0), open = smoothstep(0.12, 0.5, S.b);
        float crown = P * sqrt(max(1.0 - dome * dome, 0.0));
        // Once it has hit the ceiling its top opens like a funnel into the anvil, but
        // for the dome in the middle that shoots through.
        // (None of it with a ruler: levels waver with the billows.)
        float zf = z + (big - 0.5) * 0.09;
        float over = clamp((zf - 0.94) / 0.15, 0.0, 1.0);
        float flared = zf < 0.94 ? P + 1.1 * smoothstep(0.58, 0.94, zf) * smoothstep(0.58, 0.94, zf) : 0.55 * sqrt(max(1.0 - over * over, 0.0));
        P = mix(crown, flared, open);
        float inside = S.r - (1.0 - P);
        // Billows stand out from it by a third of its radius, less at the base.
        float body = inside * 2.6 + (big - 0.5) * mix(1.5, 2.8, smoothstep(0.0, 0.25, z)) * mix(0.35, 1.0, min(P, 1.0));
        d.x = clamp(body * 2.2, 0.0, 1.0) * smoothstep(0.0, 0.012, hf) * smoothstep(0.0, 0.08, P);
    }
    if (S.b > 0.01) {
        // Ice under the ceiling: a flat top; underneath it slopes up from the tower's
        // shoulders to a thin blade, with pouches where it is thick.
        float thick = S.b * S.b;
        float under = 0.955 - 0.12 * thick - 0.03 * smoothstep(0.0, 0.3, S.b) - 0.06 * (n.g - 0.45) * smoothstep(0.3, 0.8, S.b);
        float sheet = smoothstep(under, under + 0.045, z) * (1.0 - smoothstep(0.985, 1.015, z));
        // Its rim is not an edge but fibres that run out into nothing.
        float cover = clamp(S.b * 1.5 + (fibre - 0.5) * 0.9 - 0.12, 0.0, 1.0);
        d.y = sheet * cover * mix(0.06, 1.0, smoothstep(0.15, 0.85, S.b));
    }
    return d;
}

#endif
