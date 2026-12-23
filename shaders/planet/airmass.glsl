// The air that reaches a place, followed for some 900 km along the wind on its
// way there. It takes on the warmth and the vapour of the seas, lakes and land
// it crosses. Mountains lift it: it cools, and vapour beyond what cold air can
// hold condenses and mostly falls. Behind them it sinks, warm and dry. Cold air
// over warmer water boils up into showers; warm air over cold water turns into
// low cloud and fog. Shared by the weather map (cloud_gen.comp) and the probe
// that tells the CPU about the weather somewhere (weather_probe.comp).
#ifndef AIRMASS_GLSL
#define AIRMASS_GLSL

#include "planet/season.glsl"

uniform float uWind;
// Storm systems of the two blended epochs (from src/planet/weather.cpp, which
// also derives the wind from them): xyz centre in the epoch's advected frame,
// w angular radius; the signed twist of the cloud pattern; and in uCycV the peak
// wind (m/s) and strength.
uniform vec4 uCyc[14];
uniform float uCycTwist[14];
uniform vec2 uCycV[14];
uniform float uFa, uFb, uWa;    // advection phases and the first epoch's weight
uniform int uHasRelief;
uniform samplerCube uRelief;    // mean ground level (m), climate moisture, temperature (C), peaks above the mean (m)
uniform samplerCube uSea;       // how much is water, its mean temperature (C)
uniform float uR;               // planet radius (m)
uniform vec3 uSunLagB;          // where the sun stood a few hours ago (body frame): the ground is warmest later than noon
uniform float uFreeze;          // the water is ice below that (C)
uniform float uDiurnal;         // swing of the temperature of dry ground over a day (C)

const float PERIOD = 3.0 * 86400.0;

vec3 rotZ(vec3 p, float a) {
    float c = cos(a), s = sin(a);
    return vec3(c * p.x - s * p.y, s * p.x + c * p.y, p.z);
}

float zonalSpeed(float lat) {
    // Smooth profile: easterly trades at the equator, westerlies near 45
    // degrees, polar easterlies. Discontinuities here would tear the clouds.
    float s = 0.25 - 0.55 * cos(4.0 * lat);
    return s * uWind * 4e-6;
}

// Wind at the height of the clouds (m/s, body frame): weather::wind() of
// src/planet/weather.cpp.
vec3 windAt(vec3 d) {
    float lat = asin(clamp(d.z, -1.0, 1.0)), om = zonalSpeed(lat);
    vec3 w = vec3(-d.y, d.x, 0.0) * om * uR;
    for (int set = 0; set < 2; set++) {
        float weight = set == 0 ? uWa : 1.0 - uWa, back = -om * (set == 0 ? uFa : uFb) * PERIOD;
        vec3 q = rotZ(d, back), wc = vec3(0.0);
        for (int i = 0; i < 7; i++) {
            vec4 cy = uCyc[set * 7 + i];
            float dist = acos(clamp(dot(q, cy.xyz), -1.0, 1.0)), x = dist / cy.w;
            if (x > 5.0 || dist < 1e-4) continue;
            wc += normalize(cross(cy.xyz, q)) * (uCycTwist[set * 7 + i] >= 0.0 ? 1.0 : -1.0) * uCycV[set * 7 + i].x * x * exp(1.0 - x);
        }
        w += rotZ(wc, -back) * weight;
    }
    return w;
}

struct Air {
    vec3 wind;    // m/s, body frame, at cloud height
    float force;  // 0..1: wind enough to push it over the mountains
    float T;      // at the ground (C)
    float rh;     // relative humidity there
    float lift, sink; // how far it has just risen or sunk (m)
    float fell;   // vapour just condensed and falling
    float heat;   // warmth from water below: showers
    float chill;  // warm air over cold water: low cloud, fog
    float water;  // how much of the place is water
    float Tw;     // temperature of that water (C)
    vec4 ground;  // uRelief there
};

// Vapour that saturates air at T, relative to 0 C (it doubles every 11 C).
float satur(float T) { return exp(0.0645 * T); }

// Temperature of the ground or water surface at p.
float surfaceT(vec3 p, vec4 g, vec2 sea, out float Tw, out float Tl) {
    vec4 s = seasonAt(asin(clamp(p.z, -1.0, 1.0)));
    Tw = max(sea.y + (g.r > 5.0 ? s.z : s.y), uFreeze);
    // Land warms by day and cools by night, dry land most.
    Tl = g.b + s.x + uDiurnal * (1.0 - 0.6 * g.g) * (clamp(dot(p, uSunLagB), -0.4, 1.0) - 0.22);
    return mix(Tl, Tw, sea.x);
}

Air airAt(vec3 d) {
    Air a;
    a.wind = windAt(d);
    float U = length(a.wind);
    a.force = smoothstep(1.0, 7.0, U);
    vec3 dir = U > 0.1 ? a.wind / U : vec3(0.0);
    a.lift = a.sink = a.fell = a.heat = a.chill = 0.0;
    const int N = 16;
    const float S0 = 22000.0, GROW = 1.12; // steps, lengthening upwind
    float T = 0.0, q = 0.0, h0 = 0.0, before = 0.0;
    float len = S0 * pow(GROW, float(N - 1)), far = S0 * (pow(GROW, float(N)) - 1.0) / (GROW - 1.0);
    for (int k = N; k >= 0; k--) {
        float ang = far / uR;
        vec3 p = normalize(d * cos(ang) - dir * sin(ang));
        vec4 g = textureLod(uRelief, p, 0.0);
        vec2 sea = textureLod(uSea, p, 0.0).rg;
        float Tw, Tl, Ts = surfaceT(p, g, sea, Tw, Tl);
        // (Air climbs over the higher parts of a range, not its mean.)
        float over = 0.5 * g.a, h = g.r + over;
        Ts -= 6.5e-3 * over * (1.0 - sea.x);
        float ice = sea.x * (1.0 - smoothstep(uFreeze + 0.05, uFreeze + 1.3, Tw)); // frozen over
        float moistT = satur(Ts) * mix(0.95 * g.g, 0.88 * (1.0 - 0.6 * ice), sea.x); // vapour over that surface
        if (k == N) {
            T = Ts;
            q = min(moistT, satur(T));
        } else {
            float ds = before, dh = h - h0;
            if (dh > 0.0) {
                // Rising: 9.8 C colder per km until it is saturated, then 5.5, as
                // condensing vapour gives back its warmth.
                float toCloud = max(log(satur(T) / max(q, 1e-9)) / 6.3e-4, 0.0);
                float inCloud = max(dh - toCloud, 0.0);
                T -= 9.8e-3 * (dh - inCloud) + 5.5e-3 * inCloud;
            } else T -= 9.8e-3 * dh;
            float rain = max(q - satur(T), 0.0);
            q -= rain;
            a.fell = a.fell * exp(-ds / 28000.0) + rain / 2.6; // (drops take a while to fall and drift over the crest)
            a.lift = max(a.lift * exp(-ds / 65000.0) + dh, 0.0);
            a.sink = max(a.sink * exp(-ds / 95000.0) - dh, 0.0);
            // What it takes on from below.
            float dT = Ts - T, mixT = 1.0 - exp(-ds / 350000.0);
            a.heat = a.heat * exp(-ds / 90000.0) + sea.x * (1.0 - ice) * max(dT, 0.0) * mixT;
            a.chill = a.chill * exp(-ds / 90000.0) + sea.x * max(-dT, 0.0) * mixT;
            T += dT * mixT;
            q += (moistT - q) * (1.0 - exp(-ds / mix(1100000.0, 380000.0, sea.x)));
            q = min(q, satur(T));
        }
        h0 = h;
        before = len; // the step from here to the next place
        far = k > 0 ? S0 * (pow(GROW, float(k - 1)) - 1.0) / (GROW - 1.0) : 0.0;
        len /= GROW;
        if (k == 0) {
            a.T = T + 6.5e-3 * over;
            a.rh = clamp(q / satur(T), 0.0, 1.0);
            a.water = sea.x;
            a.Tw = Tw;
            a.ground = g;
        }
    }
    return a;
}

#endif
