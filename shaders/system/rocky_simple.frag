// Low-detail shading for rocky bodies seen from far away (before the terrain
// quadtree takes over).
#include "common/common.glsl"

in vec3 vDirBody;
in vec3 vWorldRel;
out vec4 fragColor;

uniform vec3 uCenter;
uniform vec3 uLightDir;
uniform float uIrradiance;
uniform vec3 uLightColor;
uniform vec3 uRock;
uniform vec3 uRock2;
uniform vec3 uLiquid;
uniform float uWater;
uniform float uSeed;
uniform sampler3D uNoise3D;

float tn(vec3 p) { return texture(uNoise3D, p * 0.0625).r * 2.0 - 1.0; }

void main() {
    vec3 N = normalize(vWorldRel - uCenter);
    vec3 d = normalize(vDirBody);
    float h = tn(d * 2.0 + uSeed) * 0.6 + tn(d * 5.0 + uSeed) * 0.3 + tn(d * 11.0) * 0.1;
    vec3 alb = mix(uRock2, uRock, smoothstep(-0.3, 0.4, h));
    if (uWater > 0.0 && h < mix(-0.6, 0.6, uWater)) alb = uLiquid;
    float ndl = max(dot(N, uLightDir), 0.0);
    vec3 c = alb * ndl * uLightColor * uIrradiance / PI * exposure();
    fragColor = vec4(min(c, vec3(6e4)), 1.0);
}
