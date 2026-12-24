// Puts the sky of a giant over the picture (dual-source blending: light + scene * transmittance).
#include "common/common.glsl"

layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outTrans;
uniform sampler2D uCol;    // from planet/cloud_resolve.frag
uniform sampler2D uGlow;   // lightning, of one pixel of every block
uniform int uGlowBlock;    // (0: none now)
uniform ivec2 uGlowSub;
uniform vec3 uSunColor;
uniform float uSunIrr, uFade; // how far it has taken over from the globe (0..1)

void main() {
    vec4 c = texelFetch(uCol, ivec2(gl_FragCoord.xy), 0);
    if (uGlowBlock > 0) {
        vec2 at = (gl_FragCoord.xy - 0.5 - vec2(uGlowSub)) / float(uGlowBlock) + 0.5, px = 1.0 / vec2(textureSize(uGlow, 0));
        vec4 g = textureLod(uGlow, at * px, 0.0) * 0.2;
        for (int k = 0; k < 4; k++) g += textureLod(uGlow, (at + vec2((k & 1) * 2 - 1, (k >> 1) * 2 - 1) * 0.9) * px, 0.0) * 0.2;
        c.rgb += g.rgb;
    }
    outColor = vec4(min(c.rgb * uSunIrr * uSunColor * exposure(), vec3(2e4)) * uFade, 1.0);
    outTrans = vec4(vec3(mix(1.0, c.a, uFade)), 1.0);
}
