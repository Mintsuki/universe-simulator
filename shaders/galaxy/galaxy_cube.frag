// Renders one face of the in-galaxy background cubemap by ray marching the
// host galaxy from the camera position.
#include "common/common.glsl"
#include "galaxy/galaxy_model.glsl"

in vec2 vUV;
out vec4 fragColor;

uniform int uFace;
uniform int uFaceSize;
uniform vec3 uCamGal;     // camera position in galaxy units
uniform mat3 uWorldToGal; // world direction -> galaxy-local direction
uniform float uEmitStart; // galaxy units
uniform float uGain;

vec3 cubeDir(int face, vec2 uv) {
    if (face == 0) return vec3(1.0, -uv.y, -uv.x);
    if (face == 1) return vec3(-1.0, -uv.y, uv.x);
    if (face == 2) return vec3(uv.x, 1.0, uv.y);
    if (face == 3) return vec3(uv.x, -1.0, -uv.y);
    if (face == 4) return vec3(uv.x, -uv.y, 1.0);
    return vec3(-uv.x, -uv.y, -1.0);
}

void main() {
    vec2 uv = gl_FragCoord.xy / float(uFaceSize) * 2.0 - 1.0;
    vec3 dirW = normalize(cubeDir(uFace, uv));
    vec3 rd = normalize(uWorldToGal * dirW);
    float j = interleavedGradientNoise(gl_FragCoord.xy + float(uFace) * 17.0);
    vec4 r = marchGalaxyBaked(uCamGal, rd, uEmitStart, 160, j, 1.0);
    // Stored without exposure; the sky pass applies it. Alpha keeps transmittance
    // so other galaxies behind the dust can be dimmed.
    fragColor = vec4(r.rgb * uGain, r.a);
}
