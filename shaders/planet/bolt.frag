// Lightning channel: a hot core with a soft glow (bloom does the rest).
#include "common/common.glsl"

in float vBright;
in float vAcross;
out vec4 fragColor;
uniform vec3 uBoltColor; // radiance at brightness 1 (scene units)

void main() {
    float core = 1.0 - smoothstep(0.0, 1.0, abs(vAcross));
    fragColor = vec4(min(uBoltColor * vBright * core * exposure(), vec3(2e4)), 1.0);
}
