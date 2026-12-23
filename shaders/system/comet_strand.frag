#include "common/common.glsl"

in float vAcross;
in float vBright;
flat in float vFar;
out vec4 fragColor;
uniform sampler2D uDepth;

void main() {
    float d = texelFetch(uDepth, ivec2(gl_FragCoord.xy) * 2, 0).r;
    if (d > 0.0 && viewZFromDepth(d) < vFar * 0.98) discard;
    fragColor = vec4(0.0, 0.0, vBright * exp(-0.5 * vAcross * vAcross) * 1.0e6, 0.0);
}
