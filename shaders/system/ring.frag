// Planetary rings: radial density profile with ringlets and gaps, lit from
// either side, shadowed by the planet.
#include "common/common.glsl"

in vec3 vRel;
in vec3 vLocal;
in float vR;
out vec4 fragColor;

uniform float uInner;
uniform float uOuter;
uniform float uPlanetR;
uniform float uAirR;   // top of the planet's air
uniform int uFront;    // draw what lies in front of that air (1) or behind it (0)
uniform vec3 uSunDir;
uniform float uIrr;
uniform vec3 uSunColor;
uniform vec3 uRingColor;
uniform float uSeed;
uniform mat3 uAxis;
uniform sampler3D uNoise3D;

float n1(float x, float s) { return texture(uNoise3D, vec3(x, s, 0.37) * 0.0625).r; }

void main() {
    // The air of the planet is drawn over all that is behind it. What is nearer than that comes later.
    vec3 c = vRel - vLocal;
    float far = length(vRel), along = dot(c, vRel) / far, off2 = dot(c, c) - along * along, enter = along - sqrt(max(uAirR * uAirR - off2, 0.0));
    bool front = dot(c, c) > uAirR * uAirR && (off2 >= uAirR * uAirR || along < 0.0 || far < enter);
    if (front != (uFront == 1)) discard;
    float r = length(vLocal);
    float x = (r - uInner) / (uOuter - uInner);
    if (x < 0.0 || x > 1.0) discard;
    // Many superposed ringlets at different scales.
    float d = 0.25 + 0.45 * n1(x * 6.0, uSeed) + 0.3 * n1(x * 23.0, uSeed + 3.0) + 0.25 * n1(x * 90.0, uSeed + 7.0) +
              0.15 * n1(x * 300.0, uSeed + 11.0);
    d = clamp(d - 0.35, 0.0, 1.0) * 1.6;
    // A couple of prominent gaps.
    float g1 = 0.35 + 0.3 * fract(uSeed * 0.731), g2 = 0.75 + 0.15 * fract(uSeed * 1.37);
    d *= 1.0 - 0.95 * exp(-pow((x - g1) / 0.018, 2.0));
    d *= 1.0 - 0.7 * exp(-pow((x - g2) / 0.008, 2.0));
    d *= smoothstep(0.0, 0.04, x) * smoothstep(1.0, 0.96, x);
    float alpha = clamp(d, 0.0, 0.95);
    if (alpha < 0.003) discard;

    // Planet shadow.
    float tc = dot(-vLocal, uSunDir);
    float shadow = 1.0;
    if (tc > 0.0) {
        vec3 c = vLocal + uSunDir * tc;
        shadow = smoothstep(uPlanetR * 0.98, uPlanetR * 1.02, length(c));
    }
    vec3 n = uAxis[2];
    vec3 V = -normalize(vRel);
    float lit = abs(dot(n, uSunDir));
    bool sameSide = dot(n, uSunDir) * dot(n, V) > 0.0;
    // Front side: diffuse reflection; back side: light diffusing through.
    float scatter = sameSide ? (0.15 + 0.85 * lit) : (0.35 * (1.0 - alpha) + 0.25 * pow(max(dot(-V, uSunDir), 0.0), 6.0));
    vec3 col = uRingColor * (0.75 + 0.5 * n1(x * 40.0, uSeed + 19.0));
    vec3 L = col * uIrr * uSunColor * scatter * shadow / PI;
    fragColor = vec4(min(L * exposure(), vec3(2e4)) * alpha, alpha);
}
