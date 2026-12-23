// Rain streak or snow flake: soft-edged, lit by the precomputed scene light.
#include "common/common.glsl"

in vec2 vUV;
in float vFade;
out vec4 fragColor;
uniform vec3 uLight;   // radiance of a lit flake / drop (scene units)
uniform float uAlpha;
uniform int uSnow;

void main() {
    float a;
    if (uSnow == 1) a = 1.0 - smoothstep(0.45, 1.0, length(vUV * 2.0 - 1.0));
    else if (uSnow == 2) a = (1.0 - smoothstep(0.6, 1.0, abs(vUV.x * 2.0 - 1.0))) * smoothstep(0.0, 0.25, vUV.y) * smoothstep(1.0, 0.75, vUV.y);
    else a = (1.0 - abs(vUV.x * 2.0 - 1.0)) * smoothstep(0.0, 0.3, vUV.y);
    a *= vFade * uAlpha;
    if (a < 0.003) discard;
    fragColor = vec4(min(uLight * exposure(), vec3(2e4)), a);
}
