// Direct ray march of a nearby galaxy seen from outside, drawn on a screen
// quad that bounds it. Additive over the background.
#include "common/common.glsl"
#include "galaxy/galaxy_model.glsl"

in vec2 vUV;
out vec4 fragColor;

uniform vec3 uCamGal;
uniform mat3 uWorldToGal;
uniform float uGain;
uniform int uSteps;
uniform vec2 uInvTarget;

void main() {
    vec2 ndc = (gl_FragCoord.xy * uInvTarget) * 2.0 - 1.0;
    vec3 dirW = rayDirFromNdc(ndc);
    vec3 rd = normalize(uWorldToGal * dirW);
    float j = interleavedGradientNoise(gl_FragCoord.xy + uExposureTime.w * 0.0);
    vec4 r = marchGalaxyBaked(uCamGal, rd, 0.0, uSteps, j, 0.0);
    fragColor = vec4(r.rgb * uGain * exposure(), 0.0);
}
