#include "common/common.glsl"

layout(location = 0) in vec3 aRel;
layout(location = 1) in float aFade;
out float vFade;

void main() {
    vFade = aFade;
    gl_Position = uViewProj * vec4(aRel, 1.0);
}
