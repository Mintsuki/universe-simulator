// Rain streaks and snow flakes in a box around the camera. Particles are
// anchored to the ground (body frame) and wrap around the box as the camera
// moves; each instance is one particle drawn as a 4-vertex strip.
#include "common/common.glsl"

uniform mat3 uBodyRot;   // body to world rotation
uniform vec3 uCamMod;    // camera position in the body frame, modulo uBox (m)
uniform vec3 uUpB;       // local vertical, body frame
uniform vec3 uWindB;     // horizontal drift, body frame (m/s)
uniform float uFall;     // fall speed (m/s)
uniform float uBox;      // box size (m)
uniform float uTime;     // seconds (wall clock, wrapped)
uniform float uStreak;   // rain: streak duration (s)
uniform int uSnow;

out vec2 vUV;
out float vFade;

void main() {
    float fi = float(gl_InstanceID);
    int corner = gl_VertexID;
    vec3 h = vec3(hash12(vec2(fi, 1.37)), hash12(vec2(fi * 1.13, 7.11)), hash12(vec2(fi * 0.71, 3.73)));
    float speedVar = 0.75 + 0.5 * hash12(vec2(fi, 9.2));
    vec3 vel = -uUpB * uFall * speedVar + uWindB;
    vec3 pos = h * uBox + vel * uTime;
    if (uSnow == 1) {
        // Flakes flutter sideways.
        vec3 side = normalize(cross(uUpB, vec3(0.37, 0.61, 0.7)));
        vec3 side2 = cross(uUpB, side);
        float ph = fi * 2.17;
        pos += side * 0.35 * sin(uTime * 1.3 + ph) + side2 * 0.35 * cos(uTime * 1.1 + ph * 1.7);
    }
    vec3 rel = mod(pos - uCamMod, uBox) - 0.5 * uBox;
    float dist = length(rel);
    // Hide the wrap at the box edge and particles right at the camera.
    vFade = (1.0 - smoothstep(0.32 * uBox, 0.48 * uBox, dist)) * smoothstep(0.3, 1.2, dist);

    vec3 a = uBodyRot * rel;
    vec3 velW = uBodyRot * vel;
    vec3 b = uSnow == 1 ? a : a - velW * uStreak;
    vec4 ca = uViewProj * vec4(a, 1.0), cb = uViewProj * vec4(b, 1.0);
    if (ca.w <= 0.05 || cb.w <= 0.05) { // behind the camera
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        vUV = vec2(0.0);
        return;
    }
    vec2 sa = ca.xy / ca.w, sb = cb.xy / cb.w;
    vec2 px = 2.0 * uViewport.zw; // one pixel in NDC
    int end = corner >> 1;
    float side = (corner & 1) == 1 ? 1.0 : -1.0;
    vec2 centre;
    vec2 offset;
    float z, w;
    if (uSnow == 1) {
        // Round flake (clumps ~3.5 cm across), at least a couple of pixels.
        float sizePx = max(0.035 / (dist * 2.0 * uCamInfo.y) * uViewport.y, 2.2);
        vec2 q = vec2(side, end == 1 ? 1.0 : -1.0);
        centre = sa;
        offset = q * sizePx * 0.5 * px;
        vUV = q * 0.5 + 0.5;
        z = ca.z;
        w = ca.w;
    } else {
        vec2 d = (sb - sa) / px;
        float len = length(d);
        vec2 dir = len > 1e-3 ? d / len : vec2(0.0, 1.0);
        vec2 n = vec2(-dir.y, dir.x);
        float widthPx = clamp(0.004 / (dist * 2.0 * uCamInfo.y) * uViewport.y, 0.8, 3.0);
        centre = end == 0 ? sa : sb;
        offset = n * side * widthPx * 0.5 * px;
        vUV = vec2(side * 0.5 + 0.5, float(end));
        z = end == 0 ? ca.z : cb.z;
        w = end == 0 ? ca.w : cb.w;
    }
    gl_Position = vec4((centre + offset) * w, z, w);
}
