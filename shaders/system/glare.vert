// Star glow / glare billboard around bright light sources.
#include "common/common.glsl"

uniform vec3 uCenter;     // camera-relative (m)
uniform float uSizeNdc;   // half-size in NDC (y)

out vec2 vQ;

void main() {
    vec2 c = vec2(gl_VertexID & 1, (gl_VertexID >> 1) & 1) * 2.0 - 1.0;
    vQ = c;
    vec4 clip = uViewProj * vec4(uCenter, 1.0);
    vec2 ndc = clip.xy / clip.w;
    float depth = clip.z / clip.w;
    vec2 off = c * vec2(uSizeNdc / uCamInfo.z, uSizeNdc);
    gl_Position = vec4(ndc + off, depth, 1.0);
    if (clip.w <= 0.0) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
}
