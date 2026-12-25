// Atmosphere parameters and the precomputed transmittance lookup.
#ifndef ATMO_COMMON_GLSL
#define ATMO_COMMON_GLSL

uniform sampler2D uTransLUT;
uniform float uAtmR;        // ground (datum) radius, m
uniform float uAtmTop;      // top of atmosphere radius, m
uniform vec3 uBetaR;        // Rayleigh scattering at datum (1/m)
uniform vec3 uBetaM;        // Mie scattering at datum
uniform vec3 uBetaMA;       // Mie absorption at datum
uniform vec3 uBetaO;        // ozone-like absorption (peaked layer)
uniform float uHR;
uniform float uHM;
uniform float uMieG;
uniform int uHasAtm;

vec3 transmittanceToTop(float r, float mu) {
    float h = clamp((r - uAtmR) / (uAtmTop - uAtmR), 0.0, 1.0);
    vec2 uv = vec2(clamp(mu * 0.5 + 0.5, 0.0, 1.0), sqrt(h));
    return texture(uTransLUT, uv).rgb;
}

float ozoneProfile(float h) { return max(0.0, 1.0 - abs(h - 25000.0) / 15000.0); }

float phaseRayleigh(float c) { return 3.0 / (16.0 * PI) * (1.0 + c * c); }
float phaseMie(float c, float g) {
    float g2 = g * g;
    return 3.0 / (8.0 * PI) * ((1.0 - g2) * (1.0 + c * c)) / ((2.0 + g2) * pow(max(1.0 + g2 - 2.0 * g * c, 1e-4), 1.5));
}

// Approximate sky irradiance on a horizontal surface (normalised to sun irradiance 1).
// t: sunlight transmittance down to there.
vec3 skyAmbientT(vec3 t, float muSun) {
    if (uHasAtm == 0) return vec3(0.0);
    // The whole sky is paler than single scattering at the zenith.
    vec3 tint = sqrt(uBetaR / max(max(uBetaR.r, max(uBetaR.g, uBetaR.b)), 1e-12));
    vec3 mieTint = uBetaM / max(max(uBetaM.r, max(uBetaM.g, uBetaM.b)), 1e-12);
    float thick = clamp((uBetaR.b * uHR + uBetaM.g * uHM) * 4.0, 0.0, 1.0);
    float day = smoothstep(-0.12, 0.25, muSun);
    // (What the air has taken out of a low sun's light, blue above all, is just what comes from the sky.)
    vec3 left = mix(t, vec3(dot(t, vec3(0.3, 0.5, 0.2))), 0.8);
    return mix(tint, mieTint, clamp(uBetaM.g * uHM * 8.0, 0.0, 0.8)) * left * day * 0.1 * thick + vec3(0.002) * day;
}

vec3 skyAmbient(float r, float muSun) { return skyAmbientT(transmittanceToTop(r, max(muSun, 0.02)), muSun); }

// The same under thick cloud, which lets through an even grey.
vec3 overcastAmbient(float r, float muSun) { return vec3(dot(skyAmbient(r, muSun), vec3(0.3, 0.5, 0.2))); }

#endif
