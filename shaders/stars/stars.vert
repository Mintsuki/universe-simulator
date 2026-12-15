// Resolved stars of the current galaxy as point sprites whose size and
// brightness follow their apparent magnitude.
#include "common/common.glsl"

layout(location = 0) in vec3 aPos;     // galaxy-local light years relative to anchor
layout(location = 1) in vec2 aLumTemp; // luminosity (L_sun), temperature (K)

uniform vec3 uCamAnchor;    // camera relative to anchor (galaxy-local ly)
uniform mat3 uGalToWorld;
uniform float uStarGain;
uniform float uCullNear;    // ly: closer stars are drawn by the system renderer

out vec3 vColor;
out float vSigma;

void main() {
    vec3 rel = uGalToWorld * (aPos - uCamAnchor);
    float d = length(rel);
    float flux = aLumTemp.x / (4.0 * PI * d * d);   // L_sun / ly^2
    // Perceptual magnitude scale independent of exposure: magnitude 0 is about
    // 6.4e-3 L_sun/ly^2; a gamma below 1 keeps faint stars visible but subdued.
    float v = pow(flux / 6.4e-3, 0.6) * 3.0 * uStarGain;
    // Energy-conserving gaussian for faint stars; bright ones grow slowly and
    // their peak is compressed so they read as bright points, not discs.
    float sigma = min(0.6 * pow(max(v, 1.0), 0.09), 3.0);
    float peak = v / (2.0 * PI * sigma * sigma);
    if (peak > 1.0) peak = 1.0 + log(peak) * 0.6;
    vColor = blackbody(aLumTemp.y) * peak;
    vSigma = sigma;
    gl_PointSize = ceil(sigma * 6.0);
    vec4 clip = uViewProj * vec4(rel, 1.0);
    clip.z = 0.0;
    if (d < uCullNear || peak < 0.0015) clip = vec4(2.0, 2.0, 2.0, 1.0); // cull
    gl_Position = clip;
}
