// Soft puffs of comet dust, drawn as sprites into the light buffer of the comet.
#include "common/common.glsl"

layout(location = 0) in vec4 aPos;  // relative to the camera (m), size (m)
layout(location = 1) in vec2 aArea; // light it scatters, as the area of a white screen (m2)

uniform float uPixel; // angle of a pixel here

out vec2 vP;
flat out float vPeak;
flat out float vDist;

void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2.0 - 1.0;
    float d = length(aPos.xyz);
    // (Never finer than the pixels, or it would twinkle.)
    float s = max(aPos.w, d * uPixel * 0.9);
    vec3 f = aPos.xyz / d, r = normalize(cross(f, abs(f.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0))), u = cross(r, f);
    vP = c * 2.8;
    vPeak = aArea.x / (6.2831853 * s * s);
    vDist = d;
    gl_Position = uViewProj * vec4(aPos.xyz + (r * vP.x + u * vP.y) * s, 1.0);
}
