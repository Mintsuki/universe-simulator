#include "common/common.glsl"

in vec3 vRo;
in vec3 vRdW;
flat in vec4 vQuat;
flat in vec4 vShape;
flat in vec4 vShape2;
flat in vec4 vShape3;
flat in vec4 vColor;
flat in vec4 vColor2;
flat in float vAreaFix;
flat in float vPxRadius;

uniform float uGain;
uniform sampler3D uNoise3D;

out vec4 fragColor;

vec3 qrot(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }

// Light along one view ray.
vec3 galaxyLight(vec3 rdW) {
    vec4 qc = vec4(-vQuat.xyz, vQuat.w);
    vec3 rd = normalize(qrot(qc, normalize(rdW)));
    vec3 ro = vRo;
    int type = int(vShape.y + 0.5);
    float arms = vShape.z, pitchTan = vShape.w;
    float armStart = vShape2.x, diskScale = vShape2.y, bulgeR = vShape2.z, bulgeAmp = vShape2.w;
    vec3 axes = vShape3.xyz;
    float sersic = vShape3.w;
    float seed = vColor2.w;

    // Closest approach of the ray to the centre in axis-scaled space (spheroid part).
    vec3 ros = ro / axes, rds = normalize(rd / axes);
    float tc = -dot(ros, rds);
    float b = length(ros + rds * max(tc, 0.0));
    vec3 col = vec3(0.0);
    float sigma = 0.0;
    if (type == 2) {
        // Elliptical: projected Sersic profile (path length ~ chord).
        float chord = 2.0 * sqrt(max(1.0 - b * b, 0.0));
        float d = 30.0 * exp(-7.0 * pow(max(b, 0.002) / 0.25, 1.0 / sersic)) * min(chord, 0.6) * 0.9;
        col = vColor2.rgb * d;
    } else if (type == 4) {
        float d = exp(-b * b * 6.0) * 0.08;
        vec3 pc = ro + rd * max(tc, 0.0);
        float n = texture(uNoise3D, (pc * 3.0 + seed) * 0.0625).r;
        col = mix(vColor.rgb, vec3(0.6, 0.72, 1.0), 0.5) * d * (0.4 + n * 1.2);
    } else {
        // Thin disk: intersect the z = 0 plane.
        if (abs(rd.z) > 1e-4) {
            float t = -ro.z / rd.z;
            if (t > 0.0) {
                vec2 p = (ro + rd * t).xy;
                float r = length(p);
                float fade = 1.0 - smoothstep(0.75, 1.15, r);
                float disk = exp(-r / diskScale) * fade;
                if (type != 3) {
                    float theta = atan(p.y, p.x);
                    float phi = theta - log(max(r, 1e-3) / armStart) / pitchTan;
                    float a = pow(0.5 + 0.5 * cos(arms * phi), 3.0);
                    float armFade = smoothstep(armStart * 0.6, armStart * 1.3, r);
                    float n = texture(uNoise3D, vec3(p * 2.5, seed) * 0.0625).r;
                    disk *= mix(1.0, 0.3 + 1.8 * a * (0.5 + n), armFade);
                    col += vec3(0.55, 0.7, 1.0) * disk * a * armFade * 0.5;
                }
                // Projected path through a slab of thickness ~0.03.
                float path = min(0.03 / abs(rd.z), 2.0 * sqrt(max(1.0 - r * r, 0.0)) + 0.03);
                col += vColor.rgb * disk * path * 1.0;
            }
        }
        float bulge = bulgeAmp * exp(-(2.0 * sersic - 0.33) * pow(b / bulgeR, 1.0 / sersic)) * bulgeR * 2.0;
        col += vColor2.rgb * bulge;
    }
    return col;
}

void main() {
    // Arms, thin edge-on disks and bright cores are finer than a pixel in small
    // galaxies: average several rays across it (and a little beyond).
    int n = vPxRadius < 16.0 ? 4 : (vPxRadius < 90.0 ? 2 : 1);
    vec3 dx = dFdx(vRdW), dy = dFdy(vRdW);
    float width = mix(1.8, 1.0, smoothstep(4.0, 30.0, vPxRadius));
    vec3 col = vec3(0.0);
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            vec2 o = ((vec2(float(i), float(j)) + 0.5) / float(n) - 0.5) * (n > 1 ? width : 0.0);
            col += galaxyLight(vRdW + dx * o.x + dy * o.y);
        }
    col /= float(n * n);
    float starNorm = vColor.w;
    // Radiance: surface luminosity density / 4pi, in the same units as the volume pass.
    vec3 L = col * starNorm * vShape.x / (4.0 * PI) * vAreaFix;
    fragColor = vec4(L * uGain * exposure(), 0.0);
}
