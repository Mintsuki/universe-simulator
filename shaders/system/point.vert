// Unresolved bodies (planets, moons, stars of the active system) as sprites.
#include "common/common.glsl"

layout(location = 0) in vec3 aRel;    // camera-relative position (m)
layout(location = 1) in float aFlux;  // scene flux units (L_sun / ly^2)
layout(location = 2) in vec3 aColor;

out vec3 vColor;
out float vSigma;

uniform float uGain;

void main() {
    float v = aFlux / uCamInfo.w * exposure() * uGain;
    float sigma = min(0.65 * pow(max(v, 1.0), 0.09), 3.0);
    float peak = v / (2.0 * PI * sigma * sigma);
    if (peak > 1.0) peak = 1.0 + log(peak) * 0.6;
    vColor = aColor * peak;
    vSigma = sigma;
    gl_PointSize = ceil(sigma * 6.0);
    vec4 clip = uViewProj * vec4(aRel, 1.0);
    if (peak < 0.002) clip = vec4(2.0, 2.0, 2.0, 1.0);
    gl_Position = clip;
}
