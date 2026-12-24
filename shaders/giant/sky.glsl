// The sky of a gas or ice giant close by: geometry, the maps of its clouds, and the gas between them.
// Lengths in km, heights over the datum (1 bar, about where the tops of ordinary clouds are).
//
// An upper layer of white and coloured cloud with valleys and towers, some 25 km deep on a planet like
// Jupiter; under it, through the gaps, a lower one of brown cloud. Deeper still the air itself gets
// so thick with haze that nothing can be seen: there is no ground.
#ifndef GIANT_SKY_GLSL
#define GIANT_SKY_GLSL

uniform float uR;            // radius of the datum
uniform float uU;            // the height all is measured by (about the scale height of the gas)
uniform float uGasH;         // that scale height
uniform vec3 uGasR, uGasM;   // scattering of gas and haze at the datum (1/km)
uniform vec3 uGasO;          // absorption (methane on ice giants)
uniform vec3 uSunB;          // body frame

const float BASE = -0.95, DEEP = -2.7, ROOF = 1.9; // of the upper clouds, tops of the lower ones, tops of the highest storms (in uU)

// What the maps say (giant/map.comp): three squares of the tangent plane, one inside the other.
uniform sampler2DArray uMapA; // colour, how closed the upper clouds are
uniform sampler2DArray uMapB; // how much higher or lower they stand (uU), storm towers, anvils, how far off the next of those are (km)
uniform vec3 uMapN[3], uMapE1[3], uMapE2[3];
uniform vec3 uMapHalf;

struct Place { vec3 colour; float cover; float lift, tower, anvil, away; };
Place placeAt(vec3 pB) {
    vec4 A = vec4(0.5), B = vec4(0.0);
    for (int k = 0; k < 3; k++) {
        float c = dot(pB, uMapN[k]);
        vec2 q = vec2(dot(pB, uMapE1[k]), dot(pB, uMapE2[k])) * (uR / max(c, 1.0)) / uMapHalf[k];
        float m = max(abs(q.x), abs(q.y));
        if (m > 0.99) continue;
        A = textureLod(uMapA, vec3(q * 0.5 + 0.5, float(k)), 0.0);
        B = textureLod(uMapB, vec3(q * 0.5 + 0.5, float(k)), 0.0);
        if (k < 2 && m > 0.8) { // (one melts into the next)
            q *= uMapHalf[k] / uMapHalf[k + 1];
            float w = smoothstep(0.8, 0.98, m);
            A = mix(A, textureLod(uMapA, vec3(q * 0.5 + 0.5, float(k + 1)), 0.0), w);
            B = mix(B, textureLod(uMapB, vec3(q * 0.5 + 0.5, float(k + 1)), 0.0), w);
        }
        break;
    }
    return Place(A.rgb, A.a, B.r, B.g, B.b, B.a);
}

// The clouds themselves.
uniform sampler3D uCloudNoise; // see planet/cloud_noise.comp
uniform vec3 uPat;             // the camera in the pattern (km, wrapped)
uniform vec3 uEvo[3];          // how far the patterns have moved against each other
uniform float uCell;           // size of the pattern: 1 for Jupiter

vec4 cn(vec3 p, float tile, float foot) { return textureLod(uCloudNoise, p / (tile * uCell), max(log2(foot * 128.0 / (tile * uCell)), 0.0)); }

vec3 gVert = vec3(0.0, 0.0, 1.0); // which way is up at the sample (body frame)
bool gLids = true; // with the anvils of storms
float gBody = 0.0; // cloud there before its billows are carved
float gCrease = 0.5, gUp = 0.5; // between the billows, and how high in its cloud the last sample was
// Upper clouds at a place of the pattern p, h high (uU); foot: size of what matters (km). 0..1
float upperCloud(vec3 p, float h, Place P, float foot, bool fine) {
    // Heaps well up out of the sheet and sink again, taller ones where all is lifted.
    vec4 n0 = cn(p - gVert * (h * uU) + uEvo[0] * 0.5, 688.0, foot);
    float heap = smoothstep(0.42, 0.8, n0.g * 0.55 + n0.b * 0.45);
    float top = max(P.lift, 0.0) * 0.45 + min(P.lift, 0.0) * 0.35 - 0.12 + heap * (0.62 + 0.3 * P.lift), z = (h - BASE) / (top - BASE);
    float d = gBody = 0.0;
    gUp = clamp(z, 0.0, 1.0);
    if (z > 0.0 && z < 1.45) {
        vec4 n = cn(p + uEvo[0], 128.0, foot), n2 = cn(p + uEvo[1] + 71.0, 344.0, foot);
        float lumps = n2.g * 0.42 + n2.b * 0.24 + n.g * 0.2 + n.b * 0.14, masses = n2.r * 0.6 + n.r * 0.4;
        float shape = clamp(masses * 0.45 + lumps * 0.75 - 0.08, 0.0, 1.0);
        // (Its top is a landscape: higher where the clouds are thick.)
        float hill = z / (0.55 + 0.9 * shape);
        float body = shape * smoothstep(0.0, 0.05, z) * (1.0 - smoothstep(0.62, 1.0, hill));
        d = clamp((body - 1.0 + P.cover * 0.93) / max(P.cover * 0.93, 0.2), 0.0, 1.0) * 2.6;
    }
    float hard = 1.0;
    if (P.tower > 0.02) {
        // A thunderstorm: a mountain of billows, steep, higher where the updraught is strongest.
        vec4 n = cn(p + uEvo[2] * 2.0, 128.0, foot);
        float big = n0.g * 0.14 + n0.b * 0.16 + n.g * 0.3 + n.b * 0.26 + n.a * 0.14 - 0.5, f = smoothstep(0.03, 0.75, P.tower + big * 0.34);
        float peak = -0.1 + 1.8 * f + big * 0.95, zt = (h - BASE) / (peak - BASE);
        float t = clamp((P.tower - 0.12 + big * 0.5) * 6.0, 0.0, 1.0) * smoothstep(0.0, 0.05, zt) * smoothstep(1.0, 0.86, zt) * 1.4;
        if (t > d) d = t, gUp = clamp(zt, 0.0, 1.0), hard = 0.72;
    }
    gBody = d;
    if (gLids && P.anvil > 0.02) {
        // Its top spreads under the warmer air above into a smooth flat lid, frayed at the edge.
        float a = h - (1.36 + 0.14 * P.anvil), thick = 0.05 + 0.12 * P.anvil;
        a /= a > 0.0 ? thick * 0.6 : thick * 1.6;
        if (abs(a) < 1.0) {
            vec4 n = cn(p * vec3(1.0, 1.0, 0.4), 344.0, foot), m = cn(p * vec3(1.0, 1.0, 0.5) + uEvo[1], 64.0, foot);
            float t = smoothstep(0.3, 0.62, P.anvil * 0.75 + (n.g * 0.55 + n.b * 0.45 - 0.5) * 0.6 + (m.g * 0.6 + m.b * 0.4 - 0.5) * 0.4) * (1.0 - a * a);
            gBody = max(gBody, t);
            if (t > d) { gUp = 0.95; gCrease = 0.35 + 0.3 * (1.0 - n.b); return t * 0.35; }
        }
    }
    if (d <= 0.0) return 0.0;
    d = min(d, 1.0);
    if (!fine || foot > 6.0 * uCell) return smoothstep(0.1, 0.7, d);
    // Billows upon billows, down to what a pixel shows.
    vec3 pb = p + uEvo[2];
    vec4 a = cn(pb, 32.0, foot);
    float e = a.g * 0.55 + a.b * 0.27 + a.a * 0.18;
    if (foot < 1.2 * uCell) {
        float k = 0.36 * (1.0 - smoothstep(0.3 * uCell, 1.2 * uCell, foot));
        vec4 b = cn(pb, 8.0, foot);
        e = e * (1.0 - k) + (b.g * 0.6 + b.b * 0.4) * k;
        float k3 = 0.22 * (1.0 - smoothstep(0.05 * uCell, 0.3 * uCell, foot));
        if (k3 > 0.0) { vec4 c = cn(pb, 2.0, foot); e += (c.g * 0.6 + c.b * 0.4 - 0.5) * k3; }
    }
    gCrease = 1.0 - e;
    float bite = clamp((0.5 - e) * 2.2 + 0.5, 0.0, 1.0) * 0.62 * hard;
    return smoothstep(0.0, 0.16, (d - bite) / (1.0 - bite));
}

// Height above the datum t km along a ray that starts h0 high and climbs by mu. (Written so that it is good
// to metres on a sphere of 70 000 km.)
float heightAt(float h0, float mu, float t) {
    float r0 = uR + h0, d = h0 * (2.0 * uR + h0) + 2.0 * r0 * mu * t + t * t;
    return d / (uR + sqrt(max(uR * uR + d, 0.0)));
}
// Where the ray crosses the height h: nearest and farthest (none: 1e9, -1e9).
vec2 crossing(float h0, float mu, float h) {
    float r0 = uR + h0, b = r0 * mu, c = (h0 - h) * (2.0 * uR + h0 + h), D = b * b - c;
    if (D < 0.0) return vec2(1e9, -1e9);
    float s = sqrt(D), q = b > 0.0 ? -b - s : -b + s;
    if (abs(q) < 1e-6) return vec2(0.0);
    float t1 = q, t2 = c / q;
    return vec2(min(t1, t2), max(t1, t2));
}

// What of the sun moons and rings leave at a place (from the planet's centre, km).
uniform vec2 uRingRadii;     // inner, outer (km; 0: none)
vec3 gSun = vec3(1.0);
vec3 sunLeft(vec3 pB) {
    vec3 left = eclipse(pB * 1000.0, uSunB);
    if (uRingRadii.y > 0.0) {
        float t = -pB.z / (abs(uSunB.z) > 1e-6 ? uSunB.z : 1e-6);
        if (t > 0.0) {
            float q = length(pB + uSunB * t);
            left *= 1.0 - 0.6 * smoothstep(uRingRadii.x, uRingRadii.x * 1.05, q) * smoothstep(uRingRadii.y, uRingRadii.y * 0.97, q);
        }
    }
    return left;
}

// Sunlight that gets down to h (km) through the gas, for the sine mu of the sun's height.
vec3 sunDown(float h, float mu) {
    float m = max(mu, 0.0), air = 1.0 / (m + 0.025 * exp(-11.0 * m));
    // (Seen against the curve of the planet the path is no longer than this.)
    air = min(air, sqrt(1.5708 * uR / uGasH));
    vec3 od = (uGasR + uGasM * 1.1 + uGasO) * uGasH * exp(-max(h, -4.0 * uGasH) / uGasH) * air;
    return gSun * exp(-min(od, vec3(40.0))) * smoothstep(-0.06, 0.03, mu + sqrt(max(2.0 * h / uR, 0.0)));
}
vec3 skyLight(float h, float mu) {
    vec3 tint = sqrt(uGasR / max(uGasR.r, max(uGasR.g, uGasR.b)));
    return mix(tint, vec3(1.0), 0.68) * exp(-(uGasR + uGasO) * uGasH * exp(-h / uGasH) * 0.6) * 0.085 * smoothstep(-0.12, 0.25, mu) * mix(vec3(0.06), vec3(1.0), gSun);
}

#endif
