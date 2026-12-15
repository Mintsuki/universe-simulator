#include "common/common.glsl"

layout(location = 0) in vec3 aRing; // cos, sin, 0 = inner edge / 1 = outer edge

uniform vec3 uCenter;   // camera-relative planet centre (m)
uniform mat3 uAxis;     // ring plane frame (z = planet spin axis)
uniform float uInner;
uniform float uOuter;

out vec3 vRel;          // camera-relative position
out vec3 vLocal;        // position relative to the planet centre
out float vR;

void main() {
    float r = mix(uInner, uOuter, aRing.z);
    vec3 local = uAxis * vec3(aRing.x * r, aRing.y * r, 0.0);
    vLocal = local;
    vRel = uCenter + local;
    vR = r;
    gl_Position = uViewProj * vec4(vRel, 1.0);
}
