// Volumetric galaxy model. Mirrors Galaxy::density() on the CPU so that the
// rendered glow matches where the streamed stars are.
#ifndef GALAXY_MODEL_GLSL
#define GALAXY_MODEL_GLSL

uniform int gType;          // 0 spiral, 1 barred, 2 elliptical, 3 lenticular, 4 irregular
uniform float gRadiusLy;
uniform int gArms;
uniform float gPitchTan;
uniform float gArmSharp;
uniform float gArmStrength;
uniform float gArmStart;
uniform float gDiskScale;
uniform float gDiskHeight;
uniform float gBulgeRadius;
uniform float gBulgeAmp;
uniform float gBarLength;
uniform float gSersicN;
uniform float gDust;
uniform float gTwist;
uniform vec3 gAxes;
uniform int gClumpCount;
uniform vec4 gClumps[8];
uniform vec3 gColorBulge;
uniform vec3 gColorDisk;
uniform vec3 gColorYoung;
uniform float gStarNorm;
uniform vec3 gNoiseOffset;
uniform sampler3D uNoise3D;

float tnoise(vec3 p) { return texture(uNoise3D, p * 0.0625).r * 2.0 - 1.0; }
float tnoise2(vec3 p) { return texture(uNoise3D, p * 0.0625).g * 2.0 - 1.0; }

float tfbm(vec3 p, int oct) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < oct; i++) {
        s += a * tnoise(p);
        p = p * 2.07 + vec3(1.7, 9.2, 3.1);
        a *= 0.5;
    }
    return s;
}

// Emission (linear RGB, luminosity density in L_sun/ly^3 before normalisation)
// and dust absorption (per radius unit) at galaxy-local q (units of radius).
void galaxySample(vec3 q, int detail, out vec3 emis, out float absorb) {
    emis = vec3(0.0);
    absorb = 0.0;
    vec3 nq = q + gNoiseOffset;
    if (gType == 0 || gType == 1 || gType == 3) {
        float r = length(q.xy);
        float z = abs(q.z);
        float fade = 1.0 - smoothstep(0.72, 1.12, r);
        float h = gDiskHeight * (1.0 + 0.8 * r);
        // Old stellar disk: smooth and warm.
        float disk = exp(-r / gDiskScale) * exp(-z / h) * fade;
        float armW = 1.0, young = 0.0, dustArm = 0.3, knots = 0.0;
        float armFade = smoothstep(gArmStart * 0.6, gArmStart * 1.3, r);
        if (gType != 3) {
            float theta = atan(q.y, q.x);
            float rr = max(r, 1e-3);
            float phi = theta - log(rr / gArmStart) / gPitchTan;
            phi += gTwist * 1.3 * tfbm(nq * 3.0, 3);
            float wave = 0.5 + 0.5 * cos(float(gArms) * phi);
            float arm = pow(wave, gArmSharp * 1.6);
            // Spurs and feathers branching off the arms.
            float spurPhase = float(gArms) * phi * 2.0 + 5.0 * tfbm(nq * 9.0, 2);
            float spur = pow(0.5 + 0.5 * cos(spurPhase), 10.0) * 0.45 * smoothstep(0.2, 0.7, wave);
            // Flocculent breakup of the arm ridges.
            float floc = clamp(0.55 + 0.9 * tfbm(nq * 14.0 + 3.0, 3), 0.0, 1.5);
            float armDen = (arm + spur) * floc;
            armW = mix(1.0, (1.0 - 0.5 * gArmStrength) + gArmStrength * arm * 1.4, armFade);
            young = armDen * armFade * exp(-r / (gDiskScale * 1.5)) * exp(-z / (h * 0.4)) * fade;
            float cl = texture(uNoise3D, (nq * 55.0) * 0.0625).g;
            float cl2 = texture(uNoise3D, (nq * 23.0 + 7.0) * 0.0625).b;
            knots = pow(clamp(cl * 1.5 - 0.55, 0.0, 1.0), 3.0) * young * 9.0;
            young *= 0.35 + 1.3 * pow(cl2, 2.0);
            // Dust lanes along the inner (concave) edge of each arm.
            float ad = pow(0.5 + 0.5 * cos(float(gArms) * (phi + 0.24)), gArmSharp * 2.2);
            dustArm = mix(0.35, 0.12 + 2.4 * ad + spur * 1.5, armFade);
        }
        float stars = disk * armW;
        float rs = length(q / (gAxes * gBulgeRadius));
        float bulge = gBulgeAmp * exp(-(2.0 * gSersicN - 0.33) * pow(rs, 1.0 / gSersicN));
        float bar = 0.0;
        if (gBarLength > 0.0) {
            float rb2 = pow(q.x / gBarLength, 2.0) + pow(q.y / (gBarLength * 0.28), 2.0) + pow(q.z / (gDiskHeight * 4.0), 2.0);
            bar = 1.2 * exp(-rb2 * 2.5);
        }
        vec3 hii = vec3(1.0, 0.32, 0.45);
        emis = gColorDisk * stars * 0.8 + gColorBulge * (bulge + bar) + gColorYoung * young * 2.2 + hii * knots;
        float ridge = 1.0 - abs(texture(uNoise3D, (nq * 20.0 + 11.0) * 0.0625).r * 2.0 - 1.0);
        float fil = 0.2 + 1.6 * ridge * ridge * (0.5 + tfbm(nq * 6.0, 2));
        float dz = exp(-z / (h * 0.35));
        absorb = gDust * 90.0 * exp(-r / (gDiskScale * 1.2)) * dz * fade * dustArm * max(fil, 0.0) *
                 smoothstep(gBulgeRadius * 0.3, gBulgeRadius * 1.4, r);
    } else if (gType == 2) {
        float rs = length(q / gAxes);
        float fade = 1.0 - smoothstep(0.6, 1.1, rs);
        float d = 30.0 * exp(-7.0 * pow(max(rs, 0.002) / 0.25, 1.0 / gSersicN)) * fade + 0.02 * fade * exp(-rs * 4.0);
        emis = gColorBulge * d;
    } else {
        float n = 0.6 + 0.4 * tfbm(nq * 3.0, 3);
        float d = 0.0, y = 0.0;
        for (int i = 0; i < gClumpCount; i++) {
            vec3 dq = (q - gClumps[i].xyz) / vec3(1.0, 1.0, 0.6);
            float g = exp(-dot(dq, dq) / (gClumps[i].w * gClumps[i].w));
            d += g * n;
            y += g * n * 0.6;
        }
        float f = 1.0 - smoothstep(0.8, 1.2, length(q));
        float knots = pow(clamp(0.5 + 0.5 * tnoise2(nq * 25.0), 0.0, 1.0), 5.0) * 3.0;
        emis = (gColorDisk * d + gColorYoung * y * 2.0 + vec3(1.0, 0.35, 0.55) * y * knots) * f;
        absorb = gDust * 20.0 * d * f * (0.5 + 0.5 * tnoise(nq * 12.0));
    }
}

// Ray/bounding-volume interval in galaxy units. Returns false if missed.
bool galaxyBounds(vec3 ro, vec3 rd, out float t0, out float t1) {
    float R = (gType == 2) ? 1.15 : 1.3;
    float b = dot(ro, rd);
    float c = dot(ro, ro) - R * R;
    float disc = b * b - c;
    if (disc < 0.0) return false;
    float s = sqrt(disc);
    t0 = -b - s;
    t1 = -b + s;
    if (gType == 0 || gType == 1 || gType == 3) {
        // Clip to a slab around the disk plane.
        float zmax = max(gDiskHeight * 12.0, gBulgeRadius * gAxes.z * 4.5);
        if (abs(rd.z) > 1e-6) {
            float ta = (-zmax - ro.z) / rd.z, tb = (zmax - ro.z) / rd.z;
            t0 = max(t0, min(ta, tb));
            t1 = min(t1, max(ta, tb));
        } else if (abs(ro.z) > zmax) return false;
    }
    t0 = max(t0, 0.0);
    return t1 > t0;
}

// Integrates the galaxy along a ray. ro/rd in galaxy units. tEmit: distance below
// which emission is suppressed (those stars are drawn individually).
vec4 marchGalaxy(vec3 ro, vec3 rd, float tEmit, int steps, float jitter, int detail) {
    float t0, t1;
    if (!galaxyBounds(ro, rd, t0, t1)) return vec4(0.0, 0.0, 0.0, 1.0);
    float ta = max(t0, 2e-5);
    float ratio = t1 / ta;
    vec3 L = vec3(0.0);
    float T = 1.0;
    float emitScale = gStarNorm * gRadiusLy / (4.0 * PI);
    float tPrev = ta;
    bool expo = ratio > 4.0;
    for (int i = 0; i < steps; i++) {
        float s = (float(i) + jitter) / float(steps);
        float sNext = (float(i) + 1.0) / float(steps);
        float t = expo ? ta * pow(ratio, s) : mix(ta, t1, s);
        float tn = expo ? ta * pow(ratio, sNext) : mix(ta, t1, sNext);
        float dt = tn - tPrev;
        tPrev = tn;
        vec3 e;
        float k;
        galaxySample(ro + rd * t, detail, e, k);
        float w = smoothstep(tEmit * 0.4, tEmit, t);
        float tr = exp(-k * dt);
        // Analytic integration of emission over a homogeneous step.
        vec3 contrib = k > 1e-4 ? e * (1.0 - tr) / k : e * dt;
        L += T * contrib * w * emitScale;
        T *= tr;
        if (T < 0.003) break;
    }
    return vec4(L, T);
}

// --- Baked volume variant: one texture fetch per step ---------------------
uniform sampler3D uGalVol;
uniform vec3 uGalExtent;   // half extents of the baked box, galaxy units

bool boxHit(vec3 ro, vec3 rd, vec3 ext, out float t0, out float t1) {
    vec3 inv = 1.0 / rd;
    vec3 ta = (-ext - ro) * inv, tb = (ext - ro) * inv;
    vec3 tmin = min(ta, tb), tmax = max(ta, tb);
    t0 = max(max(tmin.x, tmin.y), tmin.z);
    t1 = min(min(tmax.x, tmax.y), tmax.z);
    t0 = max(t0, 0.0);
    return t1 > t0;
}

vec4 sampleBaked(vec3 q) { return texture(uGalVol, q / uGalExtent * 0.5 + 0.5); }

vec4 marchGalaxyBaked(vec3 ro, vec3 rd, float tEmit, int steps, float jitter, float fineNoise) {
    float t0, t1;
    if (!boxHit(ro, rd, uGalExtent, t0, t1)) return vec4(0.0, 0.0, 0.0, 1.0);
    float ta = max(t0, 2e-5);
    float ratio = t1 / ta;
    bool expo = ratio > 4.0;
    vec3 L = vec3(0.0);
    float T = 1.0;
    float emitScale = gStarNorm * gRadiusLy / (4.0 * PI);
    float tPrev = ta;
    for (int i = 0; i < steps; i++) {
        float s = (float(i) + jitter) / float(steps);
        float sNext = (float(i) + 1.0) / float(steps);
        float t = expo ? ta * pow(ratio, s) : mix(ta, t1, s);
        float tn = expo ? ta * pow(ratio, sNext) : mix(ta, t1, sNext);
        float dt = tn - tPrev;
        tPrev = tn;
        vec3 q = ro + rd * t;
        vec4 v = sampleBaked(q);
        vec3 e = v.rgb;
        float k = v.a;
        if (fineNoise > 0.0) {
            // Sub-texel structure for views from inside the disk.
            float n = texture(uNoise3D, (q + gNoiseOffset) * 400.0 * 0.0625).r;
            float f = mix(1.0, 0.4 + 1.2 * n, fineNoise);
            k *= f;
            e *= mix(1.0, 0.7 + 0.6 * n, fineNoise);
        }
        float w = smoothstep(tEmit * 0.4, tEmit, t);
        float tr = exp(-k * dt);
        vec3 contrib = k > 1e-4 ? e * (1.0 - tr) / k : e * dt;
        L += T * contrib * w * emitScale;
        T *= tr;
        if (T < 0.003) break;
    }
    return vec4(L, T);
}

#endif
