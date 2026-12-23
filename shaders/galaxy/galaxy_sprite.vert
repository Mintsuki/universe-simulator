// Instanced billboards for distant galaxies. The fragment shader evaluates a
// projected (thin disk + spheroid) model so spirals keep their shape.
#include "common/common.glsl"

layout(location = 0) in vec3 iCenter;   // light years, relative to anchor
layout(location = 1) in vec4 iQuat;     // galaxy-local -> world
layout(location = 2) in vec4 iShape;    // radius(ly), type, arms, pitchTan
layout(location = 3) in vec4 iShape2;   // armStart, diskScale, bulgeRadius, bulgeAmp
layout(location = 4) in vec4 iShape3;   // axes.xyz, sersicN
layout(location = 5) in vec4 iColor;    // disk colour, starNorm
layout(location = 6) in vec4 iColor2;   // bulge colour, seed

uniform vec3 uCamAnchor; // camera relative to the anchor, light years
uniform float uGain;

out vec3 vRo;        // camera position in galaxy units (galaxy-local)
out vec3 vRdW;       // world-space view ray (unnormalised)
flat out vec4 vQuat;
flat out vec4 vShape;
flat out vec4 vShape2;
flat out vec4 vShape3;
flat out vec4 vColor;
flat out vec4 vColor2;
flat out float vAreaFix;
flat out float vPxRadius; // on-screen radius (pixels)

vec3 qrot(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }

void main() {
    vec2 corner = vec2(gl_VertexID & 1, (gl_VertexID >> 1) & 1) * 2.0 - 1.0;
    vec3 c = iCenter - uCamAnchor;
    float dist = length(c);
    float R = iShape.x * 1.25;
    // Billboard facing the camera.
    vec3 fwd = c / dist;
    vec3 up = abs(fwd.y) < 0.99 ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 right = normalize(cross(fwd, up));
    up = cross(right, fwd);
    // Keep a footprint of a few pixels, stretching the image over it; scale
    // brightness to conserve flux.
    float pxAngle = 2.0 * uCamInfo.y / uViewport.y;
    float angR = R / dist;
    float minAng = 2.5 * pxAngle;
    float grow = max(1.0, minAng / max(angR, 1e-12));
    // Cross-fade into the volumetric pass for galaxies that appear large.
    float fade = 1.0 - smoothstep(0.045, 0.06, iShape.x / dist);
    vAreaFix = fade / (grow * grow);
    vec3 p = c + (right * corner.x + up * corner.y) * R * grow;
    if (fade <= 0.0) p = vec3(0.0); // handled by the volume pass
    vRdW = c + (right * corner.x + up * corner.y) * R; // (unstretched)
    vPxRadius = max(angR, minAng) / pxAngle;
    vec4 qc = vec4(-iQuat.xyz, iQuat.w);
    vRo = qrot(qc, -c) / iShape.x;
    vQuat = iQuat;
    vShape = iShape;
    vShape2 = iShape2;
    vShape3 = iShape3;
    vColor = iColor;
    vColor2 = iColor2;
    vec4 clip = uViewProj * vec4(p, 1.0);
    clip.z = 0.0; // at infinity
    gl_Position = clip;
}
