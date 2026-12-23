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
uniform int uIceGiant;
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
        // Air pushed up over the storm freezes into bright companion clouds.
        if (uIceGiant == 1) {
            float rim = exp(-pow((r - 1.02) / 0.1, 2.0)) * smoothstep(0.1, 0.9, l.y) * smoothstep(0.35, 0.6, 0.5 + 0.5 * tn(vec3(l * 5.0, uSeed)));
            col = mix(col, vec3(0.97), rim * 0.8);
        }
    }
    float colat = acos(clamp(abs(d.z), 0.0, 1.0));
    if (uIceGiant == 1) {
        // Streaks of methane ice drawn out along the winds.
        float lat = asin(clamp(d.z, -1.0, 1.0));
        float belt = smoothstep(0.35, 0.75, sin(lat * 5.0 + uSeed * 2.0) * 0.5 + 0.5);
        float n = tfbm(vec3(d.xy * 5.0, d.z * 34.0) + uSeed + uEpoch0) * uPhaseW + tfbm(vec3(d.xy * 5.0, d.z * 34.0) + uSeed + uEpoch1) * (1.0 - uPhaseW);
        col = mix(col, vec3(0.96, 0.98, 1.0), smoothstep(0.22, 0.5, n) * belt * 0.7);
    } else if (colat < 0.62) {
        // The poles: no bands, a bluish murk of small swirls, and either a ring of
        // cyclones round one in the middle, or a six-sided jet.
        float lon = atan(d.y, d.x), pole = d.z > 0.0 ? 1.0 : -1.0;
        float k = smoothstep(0.6, 0.38, colat);
        vec3 murk = mix(uBand[1], uBand[2], 0.5) * vec3(0.72, 0.82, 1.0) * (0.75 + 0.35 * tfbm(d * 22.0 + uSeed));
        col = mix(col, murk, k * 0.75);
        bool hexagon = fract(uSeed * 3.77 + 0.25 * pole) > 0.5;
        float turn = uTime * 1.1e-5 * pole;
        if (hexagon) {
            const float S = PI / 3.0;
            float a = mod(lon + turn * 0.05, S) - 0.5 * S;
            float edge = 0.3 * cos(0.5 * S) / cos(a) * mix(1.0, 0.98, 0.5);
            float jet = exp(-pow((colat - edge) / 0.012, 2.0)) + 0.5 * exp(-pow((colat - edge * 0.88) / 0.008, 2.0));
            col = mix(col, uBand[2] * 1.15, jet * 0.65);
            float eye = exp(-pow(colat / 0.035, 2.0));
            col *= 1.0 - 0.5 * eye;
        } else {
            int n = 5 + int(fract(uSeed * 7.31) * 4.0);
            for (int i = 0; i <= n; i++) {
                float az = 6.28318 * float(i) / float(n) + turn * 0.02, ring = i == n ? 0.0 : 0.155;
                vec2 c = vec2(cos(az), sin(az)) * ring, p = vec2(cos(lon), sin(lon)) * colat - c;
                float r = length(p) / (i == n ? 0.07 : 0.062);
                if (r > 1.25) continue;
                float a = atan(p.y, p.x) * pole + turn * (1.0 + 0.2 * float(i));
                float arms = sin(a * 3.0 + log(r + 0.06) * 5.5) * 0.5 + 0.5;
                vec3 cy = mix(uBand[2] * vec3(1.0, 0.98, 0.95), uBand[0] * vec3(0.55, 0.6, 0.75), arms) * (1.0 - 0.6 * exp(-r * r * 40.0));
                col = mix(col, cy, smoothstep(1.2, 0.8, r) * 0.85);
            }
        }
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
