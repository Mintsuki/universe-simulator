// Lightning channel segments as screen-space ribbons. Each instance is one
// segment (two points, camera-relative world, from an SSBO); width in pixels.
#include "common/common.glsl"

layout(std430, binding = 5) readonly buffer Segs { vec4 segs[]; }; // a.xyz, width px; b.xyz, brightness

out float vBright;
out float vAcross;

void main() {
    vec4 A = segs[gl_InstanceID * 2], B = segs[gl_InstanceID * 2 + 1];
    vec4 ca = uViewProj * vec4(A.xyz, 1.0), cb = uViewProj * vec4(B.xyz, 1.0);
    vBright = B.w;
    int corner = gl_VertexID;
    float side = (corner & 1) == 1 ? 1.0 : -1.0;
    int end = corner >> 1;
    vAcross = side;
    if (ca.w <= 0.05 || cb.w <= 0.05) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }
    vec2 sa = ca.xy / ca.w, sb = cb.xy / cb.w;
    vec2 px = 2.0 * uViewport.zw;
    vec2 d = (sb - sa) / px;
    float len = length(d);
    vec2 dir = len > 1e-3 ? d / len : vec2(0.0, 1.0);
    vec2 n = vec2(-dir.y, dir.x);
    vec4 c = end == 0 ? ca : cb;
    vec2 s = (end == 0 ? sa : sb) + n * side * A.w * 0.5 * px;
    gl_Position = vec4(s * c.w, c.z, c.w);
}
