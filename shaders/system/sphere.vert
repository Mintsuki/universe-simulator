// Simple sphere for stars and (until the terrain is resolved) distant bodies.
#include "common/common.glsl"

layout(location = 0) in vec3 aDir;

uniform vec3 uCenter;    // camera-relative centre (m)
uniform float uRadius;
uniform mat3 uBodyRot;   // body frame -> world

out vec3 vDirBody;
out vec3 vWorldRel;

void main() {
    vDirBody = aDir;
    vec3 n = uBodyRot * aDir;
    vWorldRel = uCenter + n * uRadius;
    gl_Position = uViewProj * vec4(vWorldRel, 1.0);
}
