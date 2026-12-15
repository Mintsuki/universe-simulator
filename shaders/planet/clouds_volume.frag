// Volumetric clouds, ray marched at half resolution through the cloud shell
// (radius uCloudR to uCloudR + uCloudThick). The weather cube map gives cover,
// cloud type (height and shape), precipitation and storm activity; tileable
// Perlin-Worley noise shapes and erodes the cloud bodies. Lighting: a short
// march towards the sun for self shadowing with a multiple scattering
// approximation, plus sky ambient. Light is normalised to unit sun irradiance
// (the atmosphere pass applies the sun's colour and intensity) and composited
// there at the opacity-weighted cloud distance written here.
#include "common/common.glsl"
#include "planet/atmo_common.glsl"

in vec2 vUV;
layout(location = 0) out vec4 outCloud; // rgb: in-scattered light, a: transmittance
layout(location = 1) out float outDist; // metres to the cloud, 1e30 for none

uniform sampler2D uDepth;     // full resolution scene depth
uniform vec3 uCenterRel;      // planet centre relative to the camera (world, m)
uniform vec3 uSunDir;         // world
uniform mat3 uBodyRot;
uniform samplerCube uWeather;
uniform sampler3D uCloudNoise;
uniform float uCloudR;        // cloud base radius over low ground
uniform float uCloudThick;
uniform samplerCube uElevCube; // ground level for the weather (m)
uniform float uCloudLift;     // the most the base rises over high ground (m)
uniform vec3 uCloudColor;
uniform float uTime;
uniform int uSteps;
uniform float uDensity;       // extinction (1/m) of the densest cloud
uniform float uPxAngle;       // radians per full-resolution pixel
uniform float uWeatherTexelM; // weather map texel size on the ground (m)
uniform int uHistory;         // previous frame's result is valid
uniform sampler2D uPrevCol;
uniform sampler2D uPrevDist;
uniform mat4 uPrevViewProj;   // previous frame (rotation-only view, camera at origin)
uniform mat3 uPrevBodyRot;
uniform vec3 uPrevCenterRel;
uniform int uFrame;
uniform vec3 uCloudOffset;    // accumulated wind drift of the clouds (body frame, m, wrapped)
uniform vec3 uOffsetDelta;    // drift since the previous frame
uniform int uPrecip;          // march rain or snow shafts below the base
uniform int uSnowShafts;
uniform vec3 uRainWindB;      // wind below the clouds (body frame, m/s)
uniform float uRainFall;      // fall speed (m/s)
uniform int uFlashCount;      // lightning flashes lighting the clouds from inside
uniform vec4 uFlashes[8];     // xyz body-frame position (m), w strength

vec2 sphereHit(vec3 ro, vec3 rd, float R) {
    float tc = -dot(ro, rd);
    vec3 pc = ro + rd * tc;
    float d2 = dot(pc, pc);
    float R2 = R * R;
    if (d2 > R2) return vec2(1e30, -1e30);
    float s = sqrt(R2 - d2);
    return vec2(tc - s, tc + s);
}

float remap(float v, float lo, float hi, float nlo, float nhi) {
    return nlo + (v - lo) / max(hi - lo, 1e-5) * (nhi - nlo);
}

vec3 gWind = vec3(0.0);
float gFoot = 1.0; // pixel footprint (m) at the current sample
float gRain = 0.0; // precipitation at the last density sample

// Cloud base above a direction: the set height, or ~700 m above high ground.
float cloudBase(vec3 dirB) {
    return uCloudR + max(textureLod(uElevCube, dirB, 0.0).r + 700.0 - (uCloudR - uAtmR), 0.0);
}

// Cloud density 0..1 at a body-frame point; detail 0..1 erodes the edges.
float cloudDensity(vec3 pb, float r, float detail) {
    float hf = (r - cloudBase(pb / r)) / uCloudThick;
    if (hf <= 0.0 || hf >= 1.0) return 0.0;
    vec4 W = textureLod(uWeather, pb / r, max(log2(gFoot / uWeatherTexelM), 0.0));
    float cov = W.r;
    gRain = W.b;
    if (cov < 0.03) return 0.0;
    float type = W.g;
    // Stratus: a low flat sheet; cumulus: mid height, rounded; cumulonimbus: the
    // whole shell, widening into an anvil near the top.
    float top = mix(0.2, 1.0, type);
    float prof = smoothstep(0.0, mix(0.04, 0.12, type), hf) * (1.0 - smoothstep(top * mix(0.5, 0.8, type), top, hf));
    if (prof <= 0.0) return 0.0;
    // Perlin-Worley: value fbm carved by Worley fbm; roughly uniform over 0..1,
    // so cover maps to about the same cloud fraction.
    // Two incommensurate tilings (16 and 43 km) so the repetition never lines up.
    vec4 n = textureLod(uCloudNoise, (pb + gWind) / 16000.0, max(log2(gFoot / 125.0), 0.0));
    vec4 n2 = textureLod(uCloudNoise, (pb + gWind) / 43000.0 + vec3(0.37, 0.71, 0.13), max(log2(gFoot / 336.0), 0.0));
    float wfbm = n.g * 0.625 + n.b * 0.25 + n.a * 0.125;
    float shape = clamp(n.r * wfbm * 2.0, 0.0, 1.0);
    float shape2 = clamp(n2.r * (n2.g * 0.625 + n2.b * 0.25 + n2.a * 0.125) * 2.0, 0.0, 1.0);
    shape = clamp(shape * 0.6 + shape2 * 0.55 - 0.08, 0.0, 1.0);
    float anvil = type * smoothstep(0.75, 0.95, hf) * 0.4;
    float base = shape * prof + anvil;
    float d = clamp(remap(base, 1.0 - cov, 1.0, 0.0, 1.0), 0.0, 1.0);
    if (d > 0.0 && detail > 0.0) {
        // Erode the normalised shape (only its edges), before the density scale,
        // so thin fair-weather clouds keep their cores up close.
        // (Scales divide the 688 km drift wrap, so the wrap is seamless.)
        vec4 dn = textureLod(uCloudNoise, (pb + gWind) / 2000.0, max(log2(gFoot / 16.0), 0.0));
        float e = dn.g * 0.625 + dn.b * 0.25 + dn.a * 0.125;
        e = mix(1.0 - e, e, clamp(hf * 3.0, 0.0, 1.0)); // wispy bases, billowy tops
        d = clamp(remap(d, e * 0.3 * detail, 1.0, 0.0, 1.0), 0.0, 1.0);
    }
    return d * (0.5 + 0.5 * cov);
}

float hg(float c, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(max(1.0 + g2 - 2.0 * g * c, 1e-4), 1.5));
}

// Rain or snow below the cloud base. The precipitation at a point left the
// base below/fall seconds earlier, upwind: look the weather up there, which
// slants the shafts with the wind, and take the curtain texture from there too,
// so it streaks along the fall lines.
float gPrecipCover = 0.0;
float precipDensity(vec3 pb, float r) {
    float base = cloudBase(pb / r);
    float below = base - r;
    if (below <= 0.0) return 0.0;
    vec3 up = pb / r;
    vec3 src = pb + up * below - uRainWindB * (below / uRainFall);
    vec4 W = textureLod(uWeather, normalize(src), max(log2(gFoot / uWeatherTexelM), 0.0));
    gPrecipCover = W.r;
    float p = W.b;
    if (p < 0.03) return 0.0;
    // It rains from the cloud masses themselves: shafts hang under dense cloud.
    vec3 inCloud = src + up * (uCloudThick * 0.25);
    float cd = cloudDensity(inCloud, length(inCloud), 0.0);
    if (cd < 0.03) return 0.0;
    vec4 n = textureLod(uCloudNoise, (src + gWind) / 4000.0, max(log2(gFoot / 31.0), 0.0));
    float curtain = smoothstep(0.2, 0.8, n.g * 0.6 + n.b * 0.4);
    float d = pow(p, 1.3) * mix(0.2, 1.8, curtain) * smoothstep(0.03, 0.45, cd) * 1.4;
    // Starting just under the base; a little thinner near the ground (evaporation).
    d *= smoothstep(0.0, 250.0, below) * mix(0.7, 1.0, clamp((r - uAtmR) / max(base - uAtmR, 1.0), 0.0, 1.0));
    return d;
}

void main() {
    ivec2 hp = ivec2(gl_FragCoord.xy);
    // Farthest scene surface in this pixel's 2x2 block (reversed Z: smaller is farther).
    float dmin = 1.0;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++) dmin = min(dmin, texelFetch(uDepth, hp * 2 + ivec2(i, j), 0).r);
    vec2 ndc = vUV * 2.0 - 1.0;
    vec3 rd = rayDirFromNdc(ndc);
    vec3 fwd = -vec3(uView[0][2], uView[1][2], uView[2][2]);
    float tScene = dmin > 0.0 ? viewZFromDepth(dmin) / max(dot(rd, fwd), 1e-4) : 1e30;

    vec3 ro = -uCenterRel;
    // Shell bounds: the lowest base and the highest top anywhere.
    float Rb = uCloudR, Rt = uCloudR + uCloudThick + uCloudLift;
    outCloud = vec4(0.0, 0.0, 0.0, 1.0);
    outDist = 1e30;
    vec2 tTop = sphereHit(ro, rd, Rt);
    if (tTop.y < 0.0 || tTop.x > tTop.y) return;
    vec2 tBase = sphereHit(ro, rd, Rb);
    float r0 = length(ro);
    vec2 tg = sphereHit(ro, rd, uAtmR * 0.9995);
    float tStop = min(tScene, tg.x > 0.0 ? tg.x : 1e30);

    // The cloud shell segment.
    float t0, t1;
    if (r0 > Rt) {
        t0 = tTop.x;
        t1 = tBase.x > 0.0 && tBase.x < 1e29 ? tBase.x : tTop.y;
    } else if (r0 > Rb) {
        t0 = 0.0;
        t1 = tBase.x > 0.0 && tBase.x < 1e29 ? tBase.x : tTop.y;
    } else {
        t0 = max(tBase.y, 0.0);
        t1 = tTop.y;
    }
    t1 = min(min(t1, tStop), 300000.0);
    // The segment below the (highest) cloud base, for rain and snow.
    vec2 tPb = sphereHit(ro, rd, Rb + uCloudLift);
    float p0 = max(tPb.x, 0.0), p1 = min(min(tPb.y, tStop), 120000.0);
    bool precip = uPrecip == 1 && tPb.y > 0.0 && tPb.x < 1e29 && p1 > p0;

    gWind = uCloudOffset;
    mat3 toBody = transpose(uBodyRot);
    vec3 sunB = toBody * uSunDir;
    float cosT = dot(rd, uSunDir);
    // Forward-scattering silver lining plus a little back scattering.
    float ph0 = mix(hg(cosT, 0.75), hg(cosT, -0.2), 0.35);
    float ph1 = mix(hg(cosT, 0.4), hg(cosT, -0.1), 0.35);
    float ph2 = 1.0 / (4.0 * PI);
    // A different jitter every frame; the temporal blend below averages them.
    float jitter = fract(interleavedGradientNoise(gl_FragCoord.xy) + float(uFrame) * 0.61803399);

    vec3 L = vec3(0.0);
    float T = 1.0;
    float wsum = 0.0, tsum = 0.0;
    if (t1 > t0) {
        int N = uSteps;
        float seg = t1 - t0;
        // Steps concentrated near the camera (quadratic spacing) on long rays.
        float tPrev = t0;
        for (int i = 0; i < N; i++) {
            float s0 = (float(i) + jitter) / float(N), s1 = (float(i) + 1.0) / float(N);
            float t = t0 + seg * s0 * s0;
            float tn = t0 + seg * s1 * s1;
            float dt = tn - tPrev;
            tPrev = tn;
            vec3 p = ro + rd * t;
            float r = length(p);
            vec3 pb = toBody * p;
            float detail = 1.0 - smoothstep(15000.0, 60000.0, t);
            gFoot = max(t * uPxAngle * 2.0, dt * 0.5); // half resolution; never finer than the step
            // Beyond ~80 km the atmosphere pass takes over with the flat cloud layer
            // (a volume would only alias at that distance).
            float d = cloudDensity(pb, r, detail) * (1.0 - smoothstep(80000.0, 300000.0, t));
            if (d < 0.002) continue;
            // Raining clouds are denser and darker underneath.
            float rain = gRain;
            float sigma = d * uDensity * (1.0 + 1.5 * rain);
            // Optical depth towards the sun (coarse density, growing steps).
            float od = 0.0;
            float ls = uCloudThick * 0.04;
            vec3 q = pb;
            for (int k = 0; k < 5; k++) {
                q += sunB * ls;
                od += cloudDensity(q, length(q), 0.0) * ls;
                ls *= 1.8;
            }
            od *= uDensity;
            vec3 up = p / r;
            float mu = dot(up, uSunDir);
            vec3 Tsun = uHasAtm == 1 ? transmittanceToTop(r, mu) : vec3(1.0);
            Tsun *= smoothstep(-0.1, 0.05, mu);
            // Multiple scattering: octaves with weaker extinction and flatter phase.
            float direct = ph0 * exp(-od) + 0.5 * ph1 * exp(-od * 0.35) + 0.25 * ph2 * exp(-od * 0.12);
            // Powder: dark edges facing the sun where little light has scattered in yet.
            float powder = 1.0 - exp(-sigma * 400.0);
            float hf = (r - cloudBase(pb / r)) / uCloudThick;
            vec3 amb = (skyAmbient(r, mu) * mix(0.5, 1.0, hf) + vec3(0.002) * smoothstep(-0.1, 0.1, mu)) * (1.0 - 0.5 * rain);
            vec3 S = uCloudColor * (Tsun * direct * mix(0.6, 1.0, powder) * 2.4 + amb);
            // Lightning: storm cells light up from inside.
            for (int f = 0; f < uFlashCount; f++) {
                float fd = length(pb - uFlashes[f].xyz);
                S += vec3(0.75, 0.8, 1.0) * uFlashes[f].w * exp(-fd / 3000.0);
            }
            float stepT = exp(-sigma * dt);
            L += T * S * (1.0 - stepT);
            wsum += T * (1.0 - stepT);
            tsum += T * (1.0 - stepT) * t;
            T *= stepT;
            if (T < 0.01) break;
        }
    }

    // Rain and snow shafts: grey (rain) or whitish (snow) veils lit by what gets
    // through the clouds above, reducing visibility with distance.
    vec3 Lp = vec3(0.0);
    float Tp = 1.0, wp = 0.0, tp = 0.0;
    if (precip) {
        const int NP = 28;
        float seg = p1 - p0;
        float tPrev = p0;
        float ext = uSnowShafts == 1 ? 1.4e-3 : 7.0e-4; // per unit density: a few km in a downpour, less in snow
        for (int i = 0; i < NP; i++) {
            float s0 = (float(i) + jitter) / float(NP), s1 = (float(i) + 1.0) / float(NP);
            float t = p0 + seg * s0 * s0;
            float tn = p0 + seg * s1 * s1;
            float dt = tn - tPrev;
            tPrev = tn;
            vec3 p = ro + rd * t;
            float r = length(p);
            vec3 pb = toBody * p;
            gFoot = max(t * uPxAngle * 2.0, dt * 0.5);
            float d = precipDensity(pb, r);
            if (d < 0.002) continue;
            float sigma = d * ext;
            vec3 up = p / r;
            float mu = dot(up, uSunDir);
            vec3 Tsun = uHasAtm == 1 ? transmittanceToTop(r, mu) : vec3(1.0);
            float overcast = smoothstep(0.3, 0.9, gPrecipCover);
            vec3 sky = skyAmbient(r, mu);
            float grey = dot(sky, vec3(0.3, 0.5, 0.2));
            float albedo = uSnowShafts == 1 ? 0.9 : 0.6;
            vec3 S = albedo * (Tsun * smoothstep(-0.1, 0.05, mu) * (1.0 - 0.9 * overcast) * ph1 * 2.0 + vec3(grey) * (1.0 - 0.7 * overcast) * 1.3);
            float stepT = exp(-sigma * dt);
            Lp += Tp * S * (1.0 - stepT);
            wp += Tp * (1.0 - stepT);
            tp += Tp * (1.0 - stepT) * t;
            Tp *= stepT;
            if (Tp < 0.02) break;
        }
    }
    // Combine in viewing order: below the base the shafts are in front of the
    // clouds, from above they are behind them.
    if (r0 < cloudBase(toBody * (ro / r0))) {
        L = Lp + Tp * L;
        wsum = wp + Tp * wsum;
        tsum = tp + Tp * tsum;
        T = Tp * T;
    } else {
        L = L + T * Lp;
        wsum = wsum + T * wp;
        tsum = tsum + T * tp;
        T = T * Tp;
    }
    if (wsum > 1e-4) outDist = tsum / wsum;
    outCloud = vec4(L, T);
    float tEndRef = max(t1, p1);

    // Temporal accumulation: find where this cloud point was last frame (through
    // the body frame, as clouds turn with the planet) and blend with the history
    // there when it saw a cloud at about the same distance.
    if (uHistory == 1) {
        float tRef = outDist < 1e29 ? outDist : tEndRef;
        // Clouds drift with the wind: last frame this feature was upwind.
        vec3 pb = toBody * (ro + rd * tRef) + uOffsetDelta;
        vec3 prevRel = uPrevBodyRot * pb + uPrevCenterRel;
        vec4 pc = uPrevViewProj * vec4(prevRel, 1.0);
        if (pc.w > 0.0) {
            vec2 puv = pc.xy / pc.w * 0.5 + 0.5;
            if (all(greaterThan(puv, vec2(0.0))) && all(lessThan(puv, vec2(1.0)))) {
                vec4 hc = texture(uPrevCol, puv);
                float hd = texture(uPrevDist, puv).r;
                float expect = length(prevRel);
                // Reject only when both frames saw a cloud at clearly different
                // distances (disocclusion). Faint distant clouds are hit in some
                // frames and missed in others; rejecting those made them flicker.
                bool both = hd < 1e29 && outDist < 1e29;
                if (!both || abs(hd - expect) < expect * 0.15 + 300.0) {
                    outCloud = mix(outCloud, hc, 0.85);
                    if (both) outDist = mix(outDist, hd, 0.5);
                    else outDist = min(outDist, hd);
                }
            }
        }
    }
}
