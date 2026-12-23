// Drops and hailstones hitting the surface around the camera. Every instance is
// one impact: a spot on the ground (found in the depth buffer) that lives for a
// moment, then moves elsewhere. On water a drop throws up a crown and then a
// little jet; hailstones bounce on land and plunge into water.
#include "common/common.glsl"

uniform sampler2D uDepth;
uniform mat3 uBodyRot;
uniform vec3 uCamMod;     // camera in the body frame, modulo uBox (m)
uniform vec3 uUpB;        // local vertical, body frame
uniform float uBox;       // side of the square around the camera (m)
uniform float uGround;    // surface under the camera, relative to it (m, negative)
uniform float uWaterRel;  // water level relative to the camera (m), -1e9 for none
uniform float uTime;
uniform int uHail;
uniform float uSize;      // drop or stone diameter (m)
uniform float uGravity;   // m/s^2

out vec2 vUV;
out float vAge;
out float vFade;
flat out int vWater;
flat out float vKind; // random, for the shape

void main() {
    float fi = float(gl_InstanceID);
    float P = uHail == 1 ? 1.1 : 0.34;
    P *= sqrt(9.8 / uGravity); // splashes hang longer in weak gravity
    float cycT = uTime / P + hash12(vec2(fi, 2.7));
    float cyc = floor(cycT);
    float age = fract(cycT);
    vec2 h = vec2(hash12(vec2(fi * 0.37 + cyc * 0.113, cyc * 0.71)), hash12(vec2(fi * 0.91 + 4.0, cyc * 0.37 + fi * 0.013)));
    vec3 s1 = normalize(cross(uUpB, vec3(0.37, 0.61, 0.7))), s2 = cross(uUpB, s1);
    vec2 cam = vec2(dot(uCamMod, s1), dot(uCamMod, s2));
    vec2 rel = mod(h * uBox - cam, uBox) - 0.5 * uBox;
    vec3 pB = s1 * rel.x + s2 * rel.y + uUpB * uGround;
    vec3 p = uBodyRot * pB, up = uBodyRot * uUpB;

    gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
    vUV = vec2(0.0);
    vAge = age;
    vKind = 0.0;
    vFade = 0.0;
    vWater = 0;
    vec4 c = uViewProj * vec4(p, 1.0);
    if (c.w <= 0.05) return;
    vec2 ndc = c.xy / c.w;
    if (max(abs(ndc.x), abs(ndc.y)) > 1.0) return;
    // The real surface at that pixel.
    float d = texelFetch(uDepth, ivec2((ndc * 0.5 + 0.5) * uViewport.xy), 0).r;
    if (d <= 0.0) return;
    vec3 ray = rayDirFromNdc(ndc);
    vec3 fwd = -vec3(uView[0][2], uView[1][2], uView[2][2]);
    vec3 q = ray * (viewZFromDepth(d) / max(dot(ray, fwd), 1e-4));
    float dist = length(q);
    if (dist > uBox * 0.6 || dist < 0.4) return;
    vWater = abs(dot(q, up) - uWaterRel) < 0.35 + dist * 0.01 ? 1 : 0;

    int corner = gl_VertexID;
    vec2 k = vec2((corner & 1) == 1 ? 1.0 : -1.0, corner >= 2 ? 1.0 : -1.0);
    vec3 right = normalize(cross(ray, up));
    float size, lift = 0.0;
    if (uHail == 1 && vWater == 0) {
        // Two bounces, the second lower.
        size = uSize;
        float a = age * 1.45;
        float top = 0.12 + 0.5 * hash12(vec2(fi, cyc + 0.5));
        lift = a < 1.0 ? 4.0 * top * a * (1.0 - a) : top * 0.9 * (a - 1.0) * max(1.45 - a, 0.0) * 4.0;
        q += (s1 * (h.x - 0.5) + s2 * (h.y - 0.5)) * age * 0.7;
        q += up * (lift + size * 0.5);
        vUV = k;
    } else {
        // Crown and jet: a card standing on the surface. A drop throws up a few
        // centimetres of water, a stone about five times its own size.
        size = uHail == 1 ? clamp(uSize * 3.2, 0.03, 0.14) : (vWater == 1 ? 0.05 : 0.032) * clamp(uSize / 0.003, 0.7, 1.6);
        size *= 0.6 + 0.8 * h.x * h.y + 0.2 * h.x;
        if (uHail == 1) {
            // Over in a moment, unlike the bounce on land.
            age *= P * sqrt(uGravity / 9.8) / (1.5 * sqrt(size));
            if (age > 1.0) return;
            vAge = age;
        }
        vKind = h.y;
        q += up * size * 0.96;
        vUV = k;
    }
    // At least a pixel or two.
    float px = uCamInfo.y * 2.0 * dist / uViewport.y;
    float drawn = max(size, px * 1.6);
    vFade = (1.0 - smoothstep(uBox * 0.3, uBox * 0.5, dist)) * min(size / drawn * 1.6, 1.0);
    vec3 pos = q + right * k.x * drawn + (uHail == 1 && vWater == 0 ? normalize(cross(right, ray)) : up) * k.y * drawn;
    gl_Position = uViewProj * vec4(pos, 1.0);
    gl_Position.z *= 1.0005; // a hair in front of the surface
}
