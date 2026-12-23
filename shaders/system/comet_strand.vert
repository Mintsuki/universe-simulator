// Rays of a comet's ion tail: ribbons that always face the camera.
#include "common/common.glsl"

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aAlong;
layout(location = 2) in vec4 aShape; // which edge, half width (m), brightness

out float vAcross;
out float vBright;
flat out float vFar;

void main() {
    vec3 side = cross(aAlong, normalize(aPos));
    float s = length(side);
    // Seen from end to end there is no telling its sides, and more of it in one line of sight.
    side = s > 1e-4 ? side / s : vec3(0.0);
    vAcross = aShape.x * 2.6;
    vBright = aShape.z / max(s, 0.15);
    vFar = length(aPos);
    gl_Position = uViewProj * vec4(aPos + side * aShape.x * aShape.y * 2.6, 1.0);
}
