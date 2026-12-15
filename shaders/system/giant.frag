// Gas and ice giants: latitudinal cloud bands with shear, turbulence and storms.
#include "common/common.glsl"

in vec3 vDirBody;
in vec3 vWorldRel;
out vec4 fragColor;

uniform vec3 uCenter;
uniform float uRadius;
uniform mat3 uBodyRot;
uniform vec3 uLightDir;      // world, towards the star
uniform float uIrradiance;   // scene units
uniform vec3 uLightColor;
uniform vec3 uBand[4];
uniform float uBandCount;
uniform float uTurb;
uniform float uSeed;
uniform float uTime;         // simulation time (s), wrapped
uniform int uStorms;
uniform sampler3D uNoise3D;
// Ring shadow
uniform int uHasRings;
uniform vec2 uRingRadii;     // inner, outer (m)

float tn(vec3 p) { return texture(uNoise3D, p * 0.0625).r * 2.0 - 1.0; }
float tfbm(vec3 p) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 5; i++) { s += a * tn(p); p = p * 2.1 + 3.7; a *= 0.5; }
    return s;
}

vec3 bandColor(float x) {
    x = fract(x) * 4.0;
    int i = int(x);
    float f = smoothstep(0.0, 1.0, fract(x));
    vec3 a = uBand[i & 3], b = uBand[(i + 1) & 3];
    return mix(a, b, f);
}

vec3 giantAlbedo(vec3 d) {
    float lat = asin(clamp(d.z, -1.0, 1.0));
    // Alternating zonal jets: rotate longitude by a latitude-dependent angle.
    float jet = sin(lat * uBandCount * 0.5) * 0.6 + 0.4 * sin(lat * 3.1);
    float ang = uTime * 2e-5 * jet;
    float c = cos(ang), s = sin(ang);
    vec3 q = vec3(c * d.x - s * d.y, s * d.x + c * d.y, d.z);
    vec3 p = q * 3.0 + uSeed;
    vec2 w = vec2(tfbm(p * vec3(1.0, 1.0, 3.0)), tfbm(p * vec3(1.0, 1.0, 3.0) + 7.3));
    float latw = lat + uTurb * 0.03 * w.x + uTurb * 0.012 * tfbm(p * 6.0);
    float b = sin(latw) * uBandCount * 0.25 + 0.25 * tfbm(vec3(latw * 8.0, uSeed, 1.0));
    vec3 col = bandColor(b);
    // Belts (dark) and zones (bright) alternate with latitude.
    float zone = 0.5 + 0.5 * sin(latw * uBandCount * 1.7 + uSeed * 3.0);
    col *= mix(0.72, 1.12, smoothstep(0.25, 0.75, zone + 0.25 * tfbm(p * vec3(2.0, 2.0, 8.0))));
    // Fine eddies
    col *= 0.85 + 0.35 * tfbm(p * vec3(4.0, 4.0, 10.0) + w.y);
    // Storms: a few large ovals and many small white ones.
    for (int i = 0; i < uStorms; i++) {
        float sl = (fract(sin(uSeed * 12.9 + float(i) * 7.1) * 4375.5) - 0.5) * 1.2;
        float slon = fract(sin(uSeed * 3.3 + float(i) * 1.7) * 9375.5) * 6.2831;
        vec3 sc = vec3(cos(sl) * cos(slon), cos(sl) * sin(slon), sin(sl));
        float jetS = sin(sl * uBandCount * 0.5) * 0.6 + 0.4 * sin(sl * 3.1);
        float a2 = uTime * 2e-5 * jetS;
        sc = vec3(cos(a2) * sc.x - sin(a2) * sc.y, sin(a2) * sc.x + cos(a2) * sc.y, sc.z);
        vec3 dd = d - sc;
        float r = length(dd * vec3(1.0, 1.0, 1.8)) / (0.06 + 0.03 * float(i));
        float sw = tn(vec3(r * 3.0 - uTime * 1e-4, uSeed, float(i)));
        col = mix(col, uBand[3] * vec3(1.05, 0.8, 0.7) * (0.85 + 0.15 * sw), smoothstep(1.0, 0.6, r) * 0.85);
    }
    float smallStorms = smoothstep(0.82, 0.9, texture(uNoise3D, q * 6.0 * 0.0625 + uSeed).g);
    col = mix(col, vec3(0.95), smallStorms * 0.5);
    return col;
}

void main() {
    vec3 V = normalize(vWorldRel);
    vec3 N = normalize(vWorldRel - uCenter);
    vec3 d = normalize(vDirBody);
    vec3 alb = giantAlbedo(d);
    float ndl = dot(N, uLightDir);
    float mu = max(-dot(V, N), 0.0);
    // Soft terminator and limb darkening of a deep atmosphere.
    float diff = smoothstep(-0.05, 0.25, ndl) * max(ndl, 0.0) * 0.7 + 0.3 * smoothstep(-0.05, 0.4, ndl);
    diff *= mix(0.55, 1.0, pow(mu, 0.35));
    // Ring shadow on the planet.
    if (uHasRings == 1) {
        vec3 axis = uBodyRot[2];
        vec3 P = vWorldRel - uCenter;
        float t = -dot(P, axis) / dot(uLightDir, axis);
        if (t > 0.0) {
            float rr = length(P + uLightDir * t);
            float inr = smoothstep(uRingRadii.x, uRingRadii.x * 1.05, rr) * smoothstep(uRingRadii.y, uRingRadii.y * 0.97, rr);
            diff *= 1.0 - 0.6 * inr;
        }
    }
    vec3 c = alb * diff * uLightColor * uIrradiance / PI * exposure();
    fragColor = vec4(min(c, vec3(2e4)), 1.0);
}
