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
    float g = n3(p + vec3(t, 0, 0)) * 0.6 + n3(p * 2.3 - vec3(0, t, 0)) * 0.4;
    float gran = mix(0.82, 1.12, g);
    float spots = smoothstep(0.66, 0.74, n3(vDirBody * 3.0 + uSeed + 3.0)) * smoothstep(0.7, 0.2, abs(vDirBody.z));
    vec3 c = uColor * limb * gran * (1.0 - 0.7 * spots) * uRadiance * exposure();
    fragColor = vec4(min(c, vec3(2e4)), 1.0);
}
