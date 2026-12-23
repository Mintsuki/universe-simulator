#include "common/common.glsl"

in vec2 vP;
flat in float vPeak;
flat in float vDist;
out vec4 fragColor;
uniform sampler2D uDepth;

void main() {
    float g = exp(-0.5 * dot(vP, vP)) - 0.0198;
    if (g <= 0.0) discard;
    float d = texelFetch(uDepth, ivec2(gl_FragCoord.xy) * 2, 0).r;
    if (d > 0.0 && viewZFromDepth(d) < vDist * 0.98) discard; // behind something
    fragColor = vec4(vPeak * g * 1.0e6, 0.0, 0.0, 0.0);
}
