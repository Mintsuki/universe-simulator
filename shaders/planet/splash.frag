// One impact: hailstone, or crown and jet of a drop (see splash.vert).
#include "common/common.glsl"

in vec2 vUV;
in float vAge;
in float vFade;
flat in int vWater;
flat in float vKind;
out vec4 fragColor;
uniform vec3 uLight;
uniform int uHail;

void main() {
    float a;
    if (uHail == 1 && vWater == 0) {
        a = 1.0 - smoothstep(0.7, 1.0, length(vUV));
    } else {
        vec2 p = vec2(vUV.x, vUV.y * 0.5 + 0.5); // y: 0 at the surface, 1 at the top
        a = 0.0;
        // Droplets thrown out on arcs, the last of the crown.
        for (int k = 0; k < 7; k++) {
            float r1 = fract(vKind * 17.31 + float(k) * 0.618), r2 = fract(vKind * 43.7 + float(k * k) * 0.381), r3 = fract(r1 * 7.7 + r2 * 3.1);
            float dir = (r1 * 2.0 - 1.0) * 0.95, up = 0.12 + 0.75 * r2 * r3;
            float t = (vAge - 0.12 * r3) * 1.2;
            vec2 at = vec2(dir * (0.12 + 0.88 * t), 4.0 * up * t * (1.0 - t));
            vec2 d = (p - at) * vec2(1.0, 2.0);
            a += exp(-dot(d, d) / (0.0008 + 0.0022 * r3)) * step(0.0, at.y) * step(0.0, t) * 0.75;
        }
        if (vWater == 1) {
            // The crown opens and sinks, then a short jet rises in the middle.
            float skew = (vKind - 0.5) * 0.5;
            float open = 0.16 + 0.42 * smoothstep(0.0, 0.5, vAge);
            float hgt = 0.3 * sin(min(vAge / 0.5, 1.0) * 3.14159) * (1.0 + skew * p.x / open);
            float x = abs(p.x) / (open * (0.7 + 0.9 * p.y));
            float rim = 0.2 + 0.8 * smoothstep(0.5, 1.0, x); // thicker where one looks along the wall
            float edge = hgt * (0.8 + 0.2 * sin(p.x * 17.0 + vKind * 40.0) * sin(p.x * 7.0 + vKind * 90.0));
            a += (1.0 - smoothstep(0.85, 1.1, x)) * rim * (1.0 - smoothstep(edge * 0.5, edge + 0.05, p.y)) * smoothstep(0.02, 0.12, hgt) * 0.55;
            float t = clamp((vAge - 0.4) / 0.6, 0.0, 1.0);
            float jetH = (0.25 + 0.25 * vKind) * sin(t * 3.14159);
            float wide = mix(0.12, 0.04, clamp(p.y / max(jetH, 0.05), 0.0, 1.0));
            float px = p.x - skew * p.y * 0.5;
            a += exp(-px * px / (wide * wide)) * (1.0 - smoothstep(jetH * 0.6, jetH + 0.03, p.y)) * smoothstep(0.02, 0.1, jetH) * 0.6;
        }
        a = min(a, 1.0) * 0.7 * (1.0 - smoothstep(0.85, 1.0, vAge));
    }
    a *= vFade;
    if (a < 0.01) discard;
    fragColor = vec4(min(uLight * exposure(), vec3(2e4)), a);
}
