// Draws the cached galaxy background cubemap behind everything.
#include "common/common.glsl"

in vec2 vUV;
out vec4 fragColor;

uniform samplerCube uSky;
uniform float uSkyGain;

void main() {
    vec2 ndc = vUV * 2.0 - 1.0;
    vec3 dir = rayDirFromNdc(ndc);
    vec4 s = texture(uSky, dir);
    fragColor = vec4(s.rgb * uSkyGain * exposure(), 1.0);
}
