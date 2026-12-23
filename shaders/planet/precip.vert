// Rain streaks and snow flakes in a box around the camera. Particles are
// anchored to the ground (body frame) and wrap around the box as the camera
// moves; each instance is one particle drawn as a 4-vertex strip.
//
// The common drift (fall plus wind) is integrated on the CPU (uDrift), so a
// change of wind changes how fast the particles move, never where they are.
// On top of it every drop has its own turbulent velocity, drawn afresh each
// time it recycles (every few seconds, fading in and out), and gusts travel
// through the box with the wind, so streak angles vary from drop to drop and
// from place to place.
#include "common/common.glsl"

uniform mat3 uBodyRot;   // body to world rotation
uniform vec3 uCamMod;    // camera position in the body frame, modulo uBox (m)
uniform vec3 uDrift;     // accumulated common motion, body frame, modulo uBox (m)
uniform vec3 uUpB;       // local vertical, body frame
uniform vec3 uWindB;     // smoothed wind, body frame (m/s)
uniform float uFall;     // fall speed (m/s)
uniform float uBox;      // box size (m)
uniform float uTime;     // seconds (wall clock, wrapped)
uniform float uStreak;   // rain: streak duration (s)
uniform int uSnow;       // 0 rain, 1 snow, 2 hail, 3 blowing sand
uniform float uSize;     // hailstone diameter (m)

out vec2 vUV;
out float vFade;

void main() {
    float fi = float(gl_InstanceID);
    int corner = gl_VertexID;
    vec3 h = vec3(hash12(vec2(fi, 1.37)), hash12(vec2(fi * 1.13, 7.11)), hash12(vec2(fi * 0.71, 3.73)));
    vec3 side = normalize(cross(uUpB, vec3(0.37, 0.61, 0.7)));
    vec3 side2 = cross(uUpB, side);
    float wind = length(uWindB);

    // This drop's own turbulence, redrawn each cycle.
    const float P = 3.0;
    float cycT = uTime / P + hash12(vec2(fi, 5.5));
    float cyc = floor(cycT), tc = fract(cycT) * P;
    vec3 r = vec3(hash12(vec2(fi, cyc + 0.1)), hash12(vec2(fi + 0.5, cyc + 0.3)), hash12(vec2(fi + 0.9, cyc + 0.7))) - 0.5;
    float turb = (uSnow == 1 ? 0.6 : 0.25) * wind + (uSnow == 1 ? 0.5 : 0.3);
    vec3 dv = (side * r.x + side2 * r.y) * 2.0 * turb - uUpB * r.z * (uSnow == 1 ? 0.6 : 0.3) * uFall;
    float cycleFade = smoothstep(0.0, 0.3, tc) * smoothstep(P, P - 0.3, tc);

    vec3 pos = h * uBox + uDrift + dv * tc;
    if (uSnow == 1) {
        // Flakes flutter as they fall.
        float ph = fi * 2.17;
        pos += side * 0.35 * sin(uTime * 1.3 + ph) + side2 * 0.35 * cos(uTime * 1.1 + ph * 1.7);
    }
    vec3 rel = mod(pos - uCamMod, uBox) - 0.5 * uBox;
    float dist = length(rel);
    // Hide the wrap at the box edge and particles right at the camera.
    vFade = (1.0 - smoothstep(0.32 * uBox, 0.48 * uBox, dist)) * smoothstep(0.3, 1.2, dist) * cycleFade;

    // Gusts: waves of stronger and weaker wind travelling downwind.
    vec3 wdir = wind > 0.01 ? uWindB / wind : side;
    float gw = sin((dot(rel + uCamMod, wdir) - wind * uTime) / 9.0) * 0.6 + sin((dot(rel + uCamMod, side2) + uTime * 1.7) / 6.0) * 0.4;
    vec3 vel = -uUpB * uFall + uWindB * (1.0 + 0.3 * gw) + dv;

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
    float sgn = (corner & 1) == 1 ? 1.0 : -1.0;
    vec2 centre;
    vec2 offset;
    float z, w;
    if (uSnow == 1) {
        // Round flake (clumps ~3.5 cm across), at least a couple of pixels.
        float sizePx = max(0.035 / (dist * 2.0 * uCamInfo.y) * uViewport.y, 2.2);
        vec2 q = vec2(sgn, end == 1 ? 1.0 : -1.0);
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
        float widthPx = uSnow == 2 ? clamp(uSize / (dist * 2.0 * uCamInfo.y) * uViewport.y, 1.6, 40.0)
                                   : clamp(0.004 / (dist * 2.0 * uCamInfo.y) * uViewport.y, 0.8, 3.0);
        centre = end == 0 ? sa : sb;
        offset = n * sgn * widthPx * 0.5 * px;
        vUV = vec2(sgn * 0.5 + 0.5, float(end));
        z = end == 0 ? ca.z : cb.z;
        w = end == 0 ? ca.w : cb.w;
    }
    gl_Position = vec4((centre + offset) * w, z, w);
}
