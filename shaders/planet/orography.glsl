// The land around the camera, finer than the weather map can tell: what single
// mountains, valleys and shores do to the clouds (a square of the tangent plane,
// made by orography.comp).
#ifndef OROGRAPHY_GLSL
#define OROGRAPHY_GLSL

uniform int uOroOn;
uniform sampler2D uOro;   // r: more (+) or less (-) cloud, g: standing waves -1..1, b: top of the fog (m above datum), a: its density 0..1
uniform vec3 uOroN, uOroE1, uOroE2; // centre and axes (body frame)
uniform float uOroHalf;   // half its width over the planet's radius
uniform float uOroFade;   // 0..1: it comes into force little by little
uniform float uOroHeat;   // 1 on a warm afternoon, when what rises there wells up in heaps

// Fades to nothing at the edges of the map.
vec4 oroAt(vec3 dirB) {
    if (uOroOn == 0) return vec4(0.0);
    float c = dot(dirB, uOroN);
    if (c < 0.5) return vec4(0.0);
    vec2 q = vec2(dot(dirB, uOroE1), dot(dirB, uOroE2)) / (c * uOroHalf);
    float m = max(abs(q.x), abs(q.y));
    if (m >= 1.0) return vec4(0.0);
    vec4 o = textureLod(uOro, q * 0.5 + 0.5, 0.0);
    float w = uOroFade * (1.0 - smoothstep(0.75, 0.98, m));
    return vec4(o.rg * w, o.b, o.a * w);
}

// The weather W with that applied.
vec4 oroWeather(vec4 W, vec4 o) {
    float more = max(o.r, 0.0), less = max(-o.r, 0.0);
    // Clouds bank up against slopes and sit on summits; behind them they thin out,
    // in bands where the air swings up and down.
    W.r = 1.0 - (1.0 - W.r) * (1.0 - more);
    W.r *= 1.0 - 0.9 * less;
    W.r = clamp(W.r + 0.35 * o.g * smoothstep(0.05, 0.3, W.r), 0.0, 1.0);
    // By air that is merely pushed uphill, in sheets; by sun-warmed air (over shores with a
    // sea breeze, and slopes), in cumulus.
    W.g = max(W.g, mix(0.3 * more, 0.5 * smoothstep(0.02, 0.25, more), uOroHeat)) + 0.12 * more * W.g - 0.3 * less * W.g;
    W.b = min(W.b * (1.0 - 0.85 * less) + 0.3 * more * smoothstep(0.1, 0.5, W.b), 1.0) * smoothstep(0.1, 0.3, W.r);
    return W;
}

#endif
