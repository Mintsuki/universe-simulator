// Gas and ice giants: latitudinal cloud bands with shear, turbulence and storms.
#include "common/common.glsl"
#include "planet/shadows.glsl"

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
uniform float uPhase0, uPhase1;  // flow-map phases (s) of the two blended band patterns
uniform float uEpoch0, uEpoch1;  // their epochs (fresh eddies each epoch)
uniform float uPhaseW;           // weight of the first
uniform int uStorms;
uniform vec4 uStormPos[4];       // current centre (body frame) and radius
uniform float uStormSpin[4];     // rotation angle of each vortex
uniform float uWallTime;         // seconds, for lightning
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

float jetAt(float lat) { return sin(lat * uBandCount * 0.5) * 0.6 + 0.4 * sin(lat * 3.1); }

// The banded pattern after phaseT seconds of zonal shear from a fresh state.
vec3 bandAlbedo(vec3 d, float phaseT, float epoch) {
    float lat = asin(clamp(d.z, -1.0, 1.0));
    // Alternating zonal jets: rotate longitude by a latitude-dependent angle.
    float ang = phaseT * 4e-6 * jetAt(lat);
    float c = cos(ang), s = sin(ang);
    vec3 q = vec3(c * d.x - s * d.y, s * d.x + c * d.y, d.z);
    vec3 p = q * 3.0 + uSeed + vec3(epoch * 1.71, 0.0, 0.0);
    vec2 w = vec2(tfbm(p * vec3(1.0, 1.0, 3.0)), tfbm(p * vec3(1.0, 1.0, 3.0) + 7.3));
    float latw = lat + uTurb * 0.03 * w.x + uTurb * 0.012 * tfbm(p * 6.0);
    float b = sin(latw) * uBandCount * 0.25 + 0.25 * tfbm(vec3(latw * 8.0, uSeed, 1.0));
    vec3 col = bandColor(b);
    // Belts (dark) and zones (bright) alternate with latitude.
    float zone = 0.5 + 0.5 * sin(latw * uBandCount * 1.7 + uSeed * 3.0);
    col *= mix(0.72, 1.12, smoothstep(0.25, 0.75, zone + 0.25 * tfbm(p * vec3(2.0, 2.0, 8.0))));
    // Fine eddies
    col *= 0.85 + 0.35 * tfbm(p * vec3(4.0, 4.0, 10.0) + w.y);
    float smallStorms = smoothstep(0.82, 0.9, texture(uNoise3D, q * 6.0 * 0.0625 + uSeed + epoch * 0.37).g);
    return mix(col, vec3(0.95), smallStorms * 0.5);
}

vec3 giantAlbedo(vec3 d) {
    vec3 col = mix(bandAlbedo(d, uPhase1, uEpoch1), bandAlbedo(d, uPhase0, uEpoch0), uPhaseW);
    // Large vortices: oval storms drifting with their jet and turning slowly,
    // with spiral structure inside.
    for (int i = 0; i < uStorms; i++) {
        vec3 sc = uStormPos[i].xyz;
        float R = uStormPos[i].w;
        vec3 e1 = normalize(cross(vec3(0.0, 0.0, 1.0), sc)), e2 = cross(sc, e1);
        vec3 dd = d - sc;
        vec2 l = vec2(dot(dd, e1), dot(dd, e2) * 1.8) / R; // ovals stretched east-west
        float r = length(l);
        if (r > 1.3) continue;
        float a = atan(l.y, l.x) + uStormSpin[i] + (1.0 - r) * 2.5;
        float sw = tn(vec3(r * 4.0, cos(a) * 1.5, sin(a) * 1.5) + uSeed + float(i));
        vec3 sCol = uBand[3] * vec3(1.05, 0.78, 0.68) * (0.8 + 0.25 * sw);
        col = mix(col, sCol, smoothstep(1.0, 0.55, r) * 0.85);
        col *= 1.0 - 0.15 * smoothstep(1.25, 1.0, r) * smoothstep(0.85, 1.0, r); // dark collar
    }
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
    vec3 c = alb * diff * uLightColor * uIrradiance / PI;
    c *= eclipse(transpose(uBodyRot) * (vWorldRel - uCenter), transpose(uBodyRot) * uLightDir); // moons' shadows
    // Night side: lightning flickering in the dark belts, and auroral ovals.
    float night = smoothstep(0.05, -0.15, ndl);
    if (night > 0.0) {
        float lat = asin(clamp(d.z, -1.0, 1.0)), lon = atan(d.y, d.x);
        vec2 g = vec2(lon * 30.0, lat * 30.0);
        vec2 id = floor(g), f = fract(g) - 0.5;
        float hc = hash12(id + uSeed);
        float tt = uWallTime * 2.5 + hc * 17.0;
        float slot = floor(tt);
        float fire = step(0.993, hash12(id * 1.37 + slot * 0.731 + uSeed));
        float belt = 1.0 - smoothstep(0.3, 0.6, 0.5 + 0.5 * sin(lat * uBandCount * 1.7 + uSeed * 3.0));
        float flash = fire * belt * exp(-fract(tt) * 9.0) * exp(-dot(f, f) * 18.0);
        c += vec3(0.8, 0.85, 1.0) * flash * uIrradiance * 2e-3 * night;
        float colat = acos(abs(d.z));
        float oval = exp(-pow((colat - 0.28) / 0.035, 2.0)) * (0.5 + 0.5 * tn(vec3(lon * 3.0, uWallTime * 0.05, uSeed)));
        c += vec3(0.55, 0.35, 1.0) * oval * uIrradiance * 1.5e-4 * night;
    }
    c *= exposure();
    fragColor = vec4(min(c, vec3(2e4)), 1.0);
}
