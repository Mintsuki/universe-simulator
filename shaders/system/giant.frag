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
uniform float uWallTime;         // seconds, for lightning
uniform float uPxAngle;          // radians per pixel
#include "giant/clouds.glsl"
// Ring shadow
uniform int uHasRings;
uniform vec2 uRingRadii;     // inner, outer (m)

void main() {
    vec3 V = normalize(vWorldRel);
    vec3 N = normalize(vWorldRel - uCenter);
    vec3 d = normalize(vDirBody);
    gPx = length(vWorldRel) * uPxAngle / uRadius / sqrt(max(-dot(V, N), 0.08));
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
        // (Now and then anywhere in the belts, all the time where a storm boils up.)
        float fire = step(mix(0.996, 0.8, gFresh), hash12(id * 1.37 + slot * 0.731 + uSeed));
        float belt = 1.0 - smoothstep(0.3, 0.6, 0.5 + 0.5 * sin(lat * uBandCount * 1.7 + uSeed * 3.0));
        float flash = fire * max(belt, gFresh) * exp(-fract(tt) * 9.0) * exp(-dot(f, f) * 18.0);
        c += vec3(0.8, 0.85, 1.0) * flash * uIrradiance * 2e-3 * night;
        float colat = acos(abs(d.z));
        float oval = exp(-pow((colat - 0.28) / 0.035, 2.0)) * (0.5 + 0.5 * tn(vec3(lon * 3.0, uWallTime * 0.05, uSeed), 0.0));
        c += vec3(0.55, 0.35, 1.0) * oval * uIrradiance * 1.5e-4 * night;
    }
    c *= exposure();
    fragColor = vec4(min(c, vec3(2e4)), 1.0);
}
