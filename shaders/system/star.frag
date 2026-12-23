// Star photosphere: limb darkening, granulation and spots.
#include "common/common.glsl"

in vec3 vDirBody;
in vec3 vWorldRel;
out vec4 fragColor;

uniform vec3 uCenter;
uniform float uRadius;
uniform vec3 uColor;
uniform float uRadiance;   // scene radiance units at disk centre
uniform sampler3D uNoise3D;
uniform float uTime;
uniform float uSeed;
uniform vec3 uWhiteBalance; // of the final image: undone here, a star keeps its own colour
uniform float uResolved;   // 0: a point of light .. 1: seen as a disc, through a filter

float n3(vec3 p) { return texture(uNoise3D, p * 0.0625).r; }

void main() {
    vec3 V = normalize(vWorldRel);
    vec3 N = normalize(vWorldRel - uCenter);
    float mu = clamp(-dot(V, N), 0.0, 1.0);
    // Eddington-like limb darkening with colour dependence.
    vec3 u = vec3(0.45, 0.6, 0.75);
    vec3 limb = 1.0 - u * (1.0 - pow(vec3(mu), vec3(0.8)));
    vec3 p = vDirBody * 40.0 + uSeed;
    float t = uTime * 0.01;
    // Granules (bright cells, dark lanes) on slower, larger convection patterns.
    vec3 w = vec3(n3(p * 0.7 + t), n3(p * 0.7 + 5.0), n3(p * 0.7 + 9.0 - t)) - 0.5;
    float g = n3(p + w * 2.0 + vec3(t, 0, 0)) * 0.5 + (1.0 - abs(n3(p * 2.7 + w * 3.0 - vec3(0, t, 0)) * 2.0 - 1.0)) * 0.3 + n3(p * 7.0 + t) * 0.2;
    float big = n3(vDirBody * 7.0 + uSeed + w * 0.8);
    float gran = mix(0.62, 1.3, smoothstep(0.25, 0.8, g)) * mix(0.85, 1.12, big);
    // Spots: dark cores with a softer rim, in belts either side of the equator,
    // and bright faculae around them that show best near the limb.
    float sn = n3(vDirBody * 3.0 + uSeed + 3.0 + w * 0.15);
    float belt = smoothstep(0.75, 0.3, abs(vDirBody.z));
    float spots = (0.45 * smoothstep(0.64, 0.68, sn) + 0.45 * smoothstep(0.69, 0.72, sn)) * belt;
    float fac = smoothstep(0.55, 0.64, sn) * belt * (1.0 - mu) * 0.5;
    vec3 surf = limb * gran * (1.0 - spots) * (1.0 + fac);
    // (Capped: its glow is drawn separately, bloom of the full radiance would
    // bury half the screen.)
    vec3 full = uColor * surf * min(uRadiance * exposure(), 250.0);
    // Up close the disc is shown as through a solar filter: its own colour,
    // limb darkening and surface instead of flat white.
    vec3 tint = pow(uColor, vec3(2.0 + 1.2 * (1.0 - mu)));
    vec3 filtered = tint * surf * 1.05 / max(uWhiteBalance, vec3(0.05));
    vec3 c = mix(full, min(full, filtered), uResolved);
    fragColor = vec4(min(c, vec3(2e4)), 1.0);
}
