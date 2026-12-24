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
uniform float uPhase0, uPhase1;  // flow-map phases (s) of the two blended band patterns
uniform float uEpoch0, uEpoch1;  // their epochs (fresh eddies each epoch)
uniform float uPhaseW;           // weight of the first
// What lives in the clouds, see system/giant_weather.h.
uniform vec4 uVortexA[14];       // centre (body frame), radius (rad)
uniform vec4 uVortexB[14];       // strength, how red or dark, how much longer than high, how far turned (rad)
uniform int uVortices;
uniform vec4 uPlumeA[5];         // convective outbreaks: latitude, longitude of the head, length of the wake, width (rad)
uniform vec2 uPlumeB[5];         // strength, how fresh
uniform vec4 uCyclone[18];       // round the poles, 9 each: place (rad from the pole), size (rad), how far turned
uniform int uCyclones[2];
uniform int uHexagon[2];
uniform float uHexTurn[2], uMurkTurn;
uniform float uYears;            // clock of the belts' colours
uniform float uDays;             // clock of all that churns
uniform float uIce0, uIce1, uIceEpoch0, uIceEpoch1, uIceW; // like the phases above, for the short-lived ice clouds of ice giants
uniform float uSunZ;             // sine of the latitude the sun stands over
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

vec3 spinZ(vec3 d, float a) { return vec3(cos(a) * d.x - sin(a) * d.y, sin(a) * d.x + cos(a) * d.y, d.z); }

// The banded pattern after phaseT seconds of zonal shear from a fresh state.
vec3 bandAlbedo(vec3 d, float phaseT, float epoch) {
    float lat = asin(clamp(d.z, -1.0, 1.0));
    // Alternating zonal jets: rotate longitude by a latitude-dependent angle.
    vec3 q = spinZ(d, phaseT * 4e-6 * jetAt(lat));
    // (Eddies roll over as they are carried along: they move up through their pattern as well.)
    vec3 p = q * 3.0 + uSeed + vec3(epoch * 1.71, 0.0, phaseT * 2.4e-6);
    vec2 w = vec2(tfbm(p * vec3(1.0, 1.0, 3.0)), tfbm(p * vec3(1.0, 1.0, 3.0) + 7.3));
    float latw = lat + uTurb * 0.03 * w.x + uTurb * 0.012 * tfbm(p * 6.0);
    // Belts change colour over the years, fade under white cloud, and come back.
    float b = sin(latw) * uBandCount * 0.25 + 0.25 * tfbm(vec3(latw * 8.0, uSeed, 1.0)) + 0.09 * tn(vec3(latw * 5.0, uSeed + 3.0, uYears * 0.22));
    vec3 col = bandColor(b);
    // Belts (dark) and zones (bright) alternate with latitude.
    float zone = 0.5 + 0.5 * sin(latw * uBandCount * 1.7 + uSeed * 3.0);
    float faded = smoothstep(0.15, 0.6, tn(vec3(lat * 4.0 + 11.0, uSeed, uYears * 0.35)));
    col *= mix(mix(0.72, 1.0, faded), 1.12, smoothstep(0.25, 0.75, zone + 0.25 * tfbm(p * vec3(2.0, 2.0, 8.0))));
    // Fine eddies
    col *= 0.85 + 0.35 * tfbm(p * vec3(4.0, 4.0, 10.0) + w.y);
    // Little white clouds in torn flocks, a few days each.
    float flock = texture(uNoise3D, (q * 6.0 + vec3(0.0, 0.0, phaseT * 5e-6)) * 0.0625 + uSeed + epoch * 0.37).g;
    float bits = tfbm(p * vec3(9.0, 9.0, 26.0) + 3.0) * 2.0;
    return mix(col, vec3(0.95), smoothstep(0.55, 1.0, smoothstep(0.62, 0.9, flock) * 0.75 + 0.45 * bits) * 0.45);
}

// How freshly it boils up at a place: 0..1 (lightning goes with it).
float gFresh = 0.0;

// Convective outbreaks: white heads, and wakes torn up by the shear.
vec3 outbreaks(vec3 col, vec3 d) {
    float lat = asin(clamp(d.z, -1.0, 1.0)), lon = atan(d.y, d.x);
    gFresh = 0.0;
    for (int i = 0; i < 5; i++) {
        float strength = uPlumeB[i].x, width = uPlumeA[i].w;
        if (strength <= 0.0 || abs(lat - uPlumeA[i].x) > width * 3.5) continue;
        float way = sign(uPlumeA[i].z), len = abs(uPlumeA[i].z), x = mod((lon - uPlumeA[i].y) * way, 2.0 * PI);
        float ahead = x > PI ? x - 2.0 * PI : x; // (negative: before the head)
        // Turbulence of its own size, drawn out along the wake, that never stands still.
        vec3 q = spinZ(d, -uPlumeA[i].y);
        q = vec3(q.xy * 0.55, q.z) * (1.1 / max(width, 0.01)) + vec3(uSeed, float(i) * 7.0, uDays * 0.9);
        float n = tfbm(q) * 2.0, n2 = tfbm(q * 3.1 + 5.0) * 2.0;
        // (Waves in the wake: its edges roll up into curls.)
        float along = x / len, y = (lat - uPlumeA[i].x) / width + 0.45 * n + 0.6 * tn(vec3(x * 7.0, uSeed, uDays * 0.12 + float(i))) + 0.25 * sin(x * 2.2 / max(width, 0.01) + n * 2.0);
        float spread = mix(0.55, 1.3, smoothstep(0.0, 0.3, along)), body = along < 1.0 ? exp(-y * y / (spread * spread)) * smoothstep(1.0, 0.7, along) * smoothstep(0.0, 1.5 * width, x + 0.3 * width * n) : 0.0; // (it begins under the head, not at a line)
        // White tops stand out of it, fewer and thinner towards its end.
        float wake = smoothstep(0.35, 1.0, body * 1.15 + 0.55 * n2 + 0.25 * n - 0.45 * along) * mix(1.0, 0.55, along);
        float r = length(vec2(ahead * cos(lat) / 1.35, lat - uPlumeA[i].x)) / (width * (1.0 + 0.3 * n + 0.18 * n2));
        float head = smoothstep(1.05, 0.7, r) * uPlumeB[i].y;
        // Between the white tops, holes down to darker air.
        col *= 1.0 - 0.4 * strength * body * smoothstep(0.0, 0.6, -n2);
        // (Tops of towers in the light, and the dips between them.)
        vec3 white = vec3(0.97, 0.96, 0.93) * clamp(0.76 + 0.34 * n2 + 0.16 * n, 0.5, 1.0);
        col = mix(col, white, clamp(max(wake * strength * 0.85, head * (0.9 + 0.1 * smoothstep(-0.5, 0.0, n2))), 0.0, 1.0));
        gFresh = max(gFresh, uPlumeB[i].y * smoothstep(2.2, 0.6, r));
    }
    return col;
}

vec3 giantAlbedo(vec3 d) {
    // The bands curl round the great vortices.
    vec3 dw = d;
    for (int i = 0; i < uVortices; i++) {
        vec4 A = uVortexA[i];
        float away = distance(d, A.xyz) / A.w;
        if (away > 3.2) continue;
        float ang = 1.3 * uVortexB[i].x * exp(-away * away * 0.45) * (A.z > 0.0 ? 1.0 : -1.0);
        dw = normalize(dw * cos(ang) + cross(A.xyz, dw) * sin(ang) + A.xyz * dot(A.xyz, dw) * (1.0 - cos(ang)));
    }
    vec3 col = mix(bandAlbedo(dw, uPhase1, uEpoch1), bandAlbedo(dw, uPhase0, uEpoch0), uPhaseW);
    col = outbreaks(col, d);
    // Vortices: ovals drifting with their jet and turning, with spiral structure inside.
    for (int i = 0; i < uVortices; i++) {
        vec3 sc = uVortexA[i].xyz;
        float R = uVortexA[i].w, strength = uVortexB[i].x, red = uVortexB[i].y;
        vec3 dd = d - sc;
        if (dot(dd, dd) > R * R * 8.0 || strength <= 0.0) continue;
        vec3 e1 = normalize(cross(vec3(0.0, 0.0, 1.0), sc)), e2 = cross(sc, e1);
        vec2 l = vec2(dot(dd, e1), dot(dd, e2) * uVortexB[i].z) / R; // ovals stretched east-west
        float r = length(l);
        if (r > 1.3) continue;
        float a = atan(l.y, l.x) + uVortexB[i].w + (1.0 - r) * 2.5;
        float sw = tn(vec3(r * 4.0, cos(a) * 1.5, sin(a) * 1.5) + vec3(uSeed + float(i), 0.0, uDays * 0.05));
        vec3 white = vec3(0.93, 0.91, 0.86), brick = uBand[3] * vec3(1.05, 0.78, 0.68);
        vec3 sCol = (uIceGiant == 1 ? col * vec3(0.42, 0.52, 0.7) : mix(white, brick, red)) * (0.8 + 0.25 * sw);
        col = mix(col, sCol, smoothstep(1.0, 0.55, r) * 0.85 * strength);
        col *= 1.0 - 0.15 * strength * smoothstep(1.25, 1.0, r) * smoothstep(0.85, 1.0, r); // dark collar
        // Air pushed up over the storm freezes into bright companion clouds, which change from day to day.
        if (uIceGiant == 1) {
            float rim = exp(-pow((r - 1.02) / 0.1, 2.0)) * smoothstep(0.1, 0.9, l.y * sign(sc.z)) * smoothstep(0.3, 0.6, 0.5 + 0.5 * tn(vec3(l * 5.0, uSeed + uDays * 0.8)));
            col = mix(col, vec3(0.97), rim * 0.8 * strength);
        }
    }
    float colat = acos(clamp(abs(d.z), 0.0, 1.0));
    if (uIceGiant == 1) {
        // Methane ice drawn out along the winds, clouds of a day or two.
        float lat = asin(clamp(d.z, -1.0, 1.0));
        float belt = smoothstep(0.35, 0.75, sin(lat * 5.0 + uSeed * 2.0 + 0.7 * sin(uYears * 0.4)) * 0.5 + 0.5);
        vec3 q0 = spinZ(d, uIce0 * 4e-6 * jetAt(lat)), q1 = spinZ(d, uIce1 * 4e-6 * jetAt(lat));
        float n = tfbm(vec3(q0.xy * 5.0, d.z * 34.0 + uIce0 * 4e-6) + uSeed + uIceEpoch0) * uIceW + tfbm(vec3(q1.xy * 5.0, d.z * 34.0 + uIce1 * 4e-6) + uSeed + uIceEpoch1) * (1.0 - uIceW);
        col = mix(col, vec3(0.96, 0.98, 1.0), smoothstep(0.2, 0.46, n) * belt * 0.7);
        // The pole that has summer brightens under a hood of haze.
        float summer = smoothstep(0.1, 0.75, uSunZ * sign(d.z)) * smoothstep(0.75, 0.35, colat);
        col = mix(col, vec3(0.9, 0.96, 1.0), 0.28 * summer);
    } else if (colat < 0.62) {
        // The poles: no bands, a bluish murk of small swirls, and either a ring of
        // cyclones round one in the middle, or a six-sided jet.
        int side = d.z > 0.0 ? 0 : 1;
        float lon = atan(d.y, d.x), pole = d.z > 0.0 ? 1.0 : -1.0;
        float k = smoothstep(0.6, 0.38, colat);
        vec3 murk = mix(uBand[1], uBand[2], 0.5) * vec3(0.72, 0.82, 1.0) * (0.75 + 0.35 * tfbm(spinZ(d, uMurkTurn * pole) * 22.0 + vec3(uSeed, 0.0, uDays * 0.15)));
        col = mix(col, murk, k * 0.75);
        if (uHexagon[side] == 1) {
            const float S = PI / 3.0;
            float a = mod(lon + uHexTurn[side], S) - 0.5 * S;
            float edge = 0.3 * cos(0.5 * S) / cos(a) * mix(1.0, 0.98, 0.5);
            // (Waves run along its sides.)
            edge += 0.0022 * sin(lon * 18.0 - uDays * 1.9) + 0.0035 * tn(vec3(lon * 4.0, uDays * 0.1, uSeed));
            float jet = exp(-pow((colat - edge) / 0.012, 2.0)) + 0.5 * exp(-pow((colat - edge * 0.88) / 0.008, 2.0));
            col = mix(col, uBand[2] * 1.15, jet * 0.65);
            float eye = exp(-pow(colat / 0.035, 2.0));
            col *= 1.0 - 0.5 * eye;
        } else {
            for (int i = 0; i < uCyclones[side]; i++) {
                vec4 C = uCyclone[side * 9 + i];
                vec2 p = vec2(cos(lon), sin(lon)) * colat - C.xy;
                float r = length(p) / C.z;
                if (r > 1.25) continue;
                float a = atan(p.y, p.x) * pole + C.w;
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
        // (Now and then anywhere in the belts, all the time where a storm boils up.)
        float fire = step(mix(0.996, 0.8, gFresh), hash12(id * 1.37 + slot * 0.731 + uSeed));
        float belt = 1.0 - smoothstep(0.3, 0.6, 0.5 + 0.5 * sin(lat * uBandCount * 1.7 + uSeed * 3.0));
        float flash = fire * max(belt, gFresh) * exp(-fract(tt) * 9.0) * exp(-dot(f, f) * 18.0);
        c += vec3(0.8, 0.85, 1.0) * flash * uIrradiance * 2e-3 * night;
        float colat = acos(abs(d.z));
        float oval = exp(-pow((colat - 0.28) / 0.035, 2.0)) * (0.5 + 0.5 * tn(vec3(lon * 3.0, uWallTime * 0.05, uSeed)));
        c += vec3(0.55, 0.35, 1.0) * oval * uIrradiance * 1.5e-4 * night;
    }
    c *= exposure();
    fragColor = vec4(min(c, vec3(2e4)), 1.0);
}
