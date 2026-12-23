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
#include "planet/cloud_shape.glsl"

in vec2 vUV;
layout(location = 0) out vec4 outCloud; // rgb: in-scattered light, a: transmittance
layout(location = 1) out float outDist; // metres to the cloud, 1e30 for none

uniform sampler2D uDepth;     // full resolution scene depth
uniform vec3 uCenterRel;      // planet centre relative to the camera (world, m)
uniform vec3 uSunDir;         // world
uniform mat3 uBodyRot;
uniform float uCloudLift;     // the most the base rises over high ground (m)
uniform vec3 uCloudColor;
uniform float uTime;
uniform int uSteps;
uniform float uDensity;       // extinction (1/m) of the densest cloud
uniform float uPxAngle;       // radians per full-resolution pixel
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
    vec4 W = weatherAt(normalize(src));
    gPrecipCover = W.r;
    float p = W.b;
    if (p < 0.03) return 0.0;
    // It rains from the cloud masses themselves: shafts hang under dense cloud.
    vec3 inCloud = src + up * (uCloudThick * 0.45 * cloudTop(W.g));
    float cd = cloudShape(inCloud, length(inCloud), W, base, 0.0);
    if (cd < 0.03) return 0.0;
    vec4 n = textureLod(uCloudNoise, (src + gWind) / 4000.0, max(log2(gFoot / 31.0), 0.0));
    // Curtains with real gaps between them: seen from inside, an even veil is just
    // grey fog, while shafts let the country and the light beyond show through.
    float curtain = smoothstep(0.3, 0.72, n.g * 0.6 + n.b * 0.4);
    float d = pow(p, 1.3) * mix(0.06, 1.9, curtain * curtain) * smoothstep(0.03, 0.45, cd) * 1.4;
    // Starting just under the base; a little thinner near the ground (evaporation).
    d *= smoothstep(0.0, 250.0, below) * mix(0.7, 1.0, clamp((r - uAtmR) / max(base - uAtmR, 1.0), 0.0, 1.0));
    return d;
}

#include "planet/tornado.glsl"

uniform int uFogOn;
uniform vec2 uFogBand;   // lowest and highest it can lie (m above datum)

// Fog in the valleys and over cold water (see orography.comp): light and
// transmittance along the ray, and its distance.
vec4 marchFog(vec3 ro, vec3 rd, float tStop, mat3 toBody, float jitter, out float dist) {
    dist = 1e30;
    float R0 = uAtmR + uFogBand.x, R1 = uAtmR + uFogBand.y;
    vec2 hi = sphereHit(ro, rd, R1), lo = sphereHit(ro, rd, R0);
    if (hi.y <= 0.0 || hi.x > 1e29) return vec4(0.0, 0.0, 0.0, 1.0);
    float a = max(hi.x, 0.0), b = min(min(hi.y, tStop), 90000.0);
    if (lo.x > 0.0 && lo.x < 1e29) b = min(b, lo.x);
    if (b <= a) return vec4(0.0, 0.0, 0.0, 1.0);
    vec3 L = vec3(0.0);
    float T = 1.0, ws = 0.0, ts = 0.0, cosT = dot(rd, uSunDir);
    float ph = mix(hg(cosT, 0.6), 1.0 / (4.0 * PI), 0.4);
    // Clouds overhead keep the sun off it.
    float sunny = 1.0 - 0.9 * smoothstep(0.35, 0.9, textureLod(uWeather, normalize(toBody * ro), 2.0).r);
    const int N = 28;
    float prev = a;
    // Closer steps towards the ground the ray ends on, if it comes from above, or
    // else near the eye.
    bool down = b >= tStop - 1.0 && a > 0.0;
    for (int i = 0; i < N; i++) {
        float s = float(i + 1) / float(N);
        float t1 = a + (b - a) * (down ? 1.0 - (1.0 - s) * (1.0 - s) : s * s);
        float dt = t1 - prev, t = prev + dt * fract(jitter + float(i) * 0.618034);
        prev = t1;
        vec3 pb = toBody * (ro + rd * t);
        float r = length(pb);
        vec4 o = oroAt(pb / r);
        if (o.a < 0.01) continue;
        float depth = o.b - (r - uAtmR); // under its top
        if (depth < -60.0) continue;
        // A ragged top, in slow heaps.
        float n = textureLod(uCloudNoise, (pb + gWind * 0.2) / 3000.0, max(log2(t * uPxAngle * 2.0 / 23.0), 0.0)).g;
        float d = o.a * smoothstep(-25.0, 45.0, depth + (n - 0.45) * 90.0);
        if (d < 0.003) continue;
        float sigma = d * 0.011;
        float mu = dot(pb / r, toBody * uSunDir);
        vec3 Tsun = uHasAtm == 1 ? transmittanceToTop(r, mu) : vec3(1.0);
        // (A low sun spreads its light over a wide stretch of fog, and hills keep it out
        // of the valleys.)
        Tsun *= smoothstep(-0.05, 0.04, mu) * sunny * mix(0.05, 1.0, smoothstep(0.02, 0.22, mu));
        // It comes in from the top, weaker and weaker and from all sides.
        float od = max(depth, 0.0) * 0.011 * o.a / max(mu, 0.12);
        vec3 S = Tsun * (ph * exp(-od) + 0.09 * exp(-od * 0.18)) * 2.2 + mix(overcastAmbient(r, mu), skyAmbient(r, mu), 0.5) * 1.05;
        float st = exp(-sigma * dt);
        L += T * S * uCloudColor * (1.0 - st);
        ws += T * (1.0 - st);
        ts += T * (1.0 - st) * t;
        T *= st;
        if (T < 0.015) break;
    }
    if (ws > 1e-3) dist = ts / ws;
    return vec4(L, T);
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
        // Strides grow with distance. Through clear air they are long; on meeting a
        // cloud the ray backs up and walks through it in fine steps, so clouds
        // close by keep their small billows.
        float t = t0 + jitter * clamp(t0 * 0.03, 25.0, 4000.0) * 2.5;
        int walk = 0; // fine steps left before striding again
        for (int i = 0; i < uSteps && t < t1; i++) {
            // (Lengthening as the budget runs down, so that long shallow rays reach the
            // far clouds; where some ran out before, the edge between them was speckled.)
            float dt = clamp(t * 0.03, 25.0, 4000.0) * (walk > 0 ? 1.0 : 2.5) * (1.0 + 0.06 * max(float(i) - 60.0, 0.0));
            vec3 p = ro + rd * t;
            float r = length(p);
            vec3 pb = toBody * p;
            float detail = 1.0 - smoothstep(15000.0, 60000.0, t);
            gFoot = max(t * uPxAngle * 2.0, dt * 0.5); // half resolution; never finer than the step
            // Beyond ~80 km the atmosphere pass takes over with the flat cloud layer
            // (a volume would only alias at that distance).
            float d = cloudDensity(pb, r, detail) * (1.0 - smoothstep(80000.0, 300000.0, t));
            if (d < 0.002) {
                // Longer strides still where the weather has no cloud to run into.
                t += dt * (walk == 0 && gClear > 0.5 ? 2.4 : 1.0);
                walk = max(walk - 1, 0);
                continue;
            }
            if (walk == 0) {
                walk = 6;
                t = max(t - dt * (0.55 + 0.35 * jitter), t0);
                continue;
            }
            walk = 6;
            // Raining clouds are denser and darker underneath.
            float rain = gRain;
            float sigma = d * uDensity * (1.0 + 1.5 * rain);
            // Optical depth towards the sun (coarse density, growing steps, the
            // weather taken as constant over those few kilometres).
            float od = 0.0;
            bool brief = t > 40000.0 || T < 0.25; // far away or deep inside: fewer, longer steps
            float ls = mix(4000.0, uCloudThick, smoothstep(0.6, 0.95, gW.g)) * (brief ? 0.09 : 0.04), grow = brief ? 2.4 : 1.8;
            int NL = brief ? 3 : 5;
            vec3 q = pb;
            vec4 Ws = gW;
            float Bs = gBase;
            for (int k = 0; k < NL; k++) {
                q += sunB * ls;
                od += cloudShape(q, length(q), Ws, Bs, 0.0) * ls;
                ls *= grow;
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
            float hf = clamp((r - Bs) / uCloudThick / cloudTop(Ws.g), 0.0, 1.0);
            // Sky light on the tops; inside and underneath, light that has scattered
            // many times is grey.
            vec3 amb = (mix(overcastAmbient(r, mu), skyAmbient(r, mu), 0.25 + 0.5 * hf) * mix(0.55, 1.0, hf) + vec3(0.002) * smoothstep(-0.1, 0.1, mu)) *
                       (1.0 - 0.4 * rain);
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
            if (T < 0.02) break;
            t += dt;
        }
    }

    // Rain and snow shafts: grey (rain) or whitish (snow) veils lit by what gets
    // through the clouds above, reducing visibility with distance.
    vec3 Lp = vec3(0.0);
    float Tp = 1.0, wp = 0.0, tp = 0.0;
    // A tornado stands somewhere in the rain: note what lies in front of it.
    float tTw = 1e30;
    vec4 tw = vec4(0.0, 0.0, 0.0, 1.0);
    if (uTwCount > 0) tw = marchTornadoes(ro, rd, tStop, toBody, jitter, tTw);
    vec3 LpAt = vec3(0.0);
    float TpAt = 1.0;
    bool twDone = false;
    if (precip) {
        const int NP = 22;
        float seg = p1 - p0;
        float tPrev = p0;
        float ext = uSnowShafts == 1 ? 1.1e-3 : 4.5e-4; // per unit density: some km in a downpour, less in snow
        for (int i = 0; i < NP; i++) {
            float s0 = (float(i) + jitter) / float(NP), s1 = (float(i) + 1.0) / float(NP);
            float t = p0 + seg * s0 * s0;
            float tn = p0 + seg * s1 * s1;
            float dt = tn - tPrev;
            tPrev = tn;
            if (!twDone && t > tTw) { LpAt = Lp; TpAt = Tp; twDone = true; }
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
            // Lit like the underside of the clouds it falls from; no sun gets through
            // a closed deck.
            vec3 amb = mix(overcastAmbient(r, mu), skyAmbient(r, mu), 0.35);
            float albedo = uSnowShafts == 1 ? 0.9 : 0.6;
            vec3 S = albedo * (Tsun * smoothstep(-0.1, 0.05, mu) * (1.0 - overcast) * ph1 * 2.0 + amb * (1.0 - 0.6 * overcast) * 1.3);
            float stepT = exp(-sigma * dt);
            Lp += Tp * S * (1.0 - stepT);
            wp += Tp * (1.0 - stepT);
            tp += Tp * (1.0 - stepT) * t;
            Tp *= stepT;
            if (Tp < 0.02) break;
        }
    }
    if (tw.a < 0.999) {
        if (!twDone) { LpAt = Lp; TpAt = Tp; }
        // Rain in front, the funnel, the rest of the rain behind it.
        vec3 behind = (Lp - LpAt) / max(TpAt, 1e-4);
        float Tbehind = Tp / max(TpAt, 1e-4);
        Lp = LpAt + TpAt * (tw.rgb + tw.a * behind);
        Tp = TpAt * tw.a * Tbehind;
        float wt = 1.0 - tw.a;
        wp += wt;
        tp += wt * tTw;
    }
    if (uFogOn == 1) {
        // In front of the rain or behind it, whichever is nearer.
        float tF;
        vec4 fog = marchFog(ro, rd, tStop, toBody, jitter, tF);
        if (fog.a < 0.999) {
            bool front = tF < 1e29 && (wp < 1e-4 || tF < tp / wp);
            Lp = front ? fog.rgb + fog.a * Lp : Lp + Tp * fog.rgb;
            wp = front ? (1.0 - fog.a) + fog.a * wp : wp + Tp * (1.0 - fog.a);
            tp = front ? (1.0 - fog.a) * tF + fog.a * tp : tp + Tp * (1.0 - fog.a) * tF;
            Tp *= fog.a;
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
                // Distrust it only when both frames saw a cloud at clearly different
                // distances (disocclusion) and the view is moving. Faint distant
                // clouds are hit in some frames and missed in others, and where two
                // layers overlap the jitter picks either: dropping the history there
                // made them flicker and speckle.
                bool both = hd < 1e29 && outDist < 1e29;
                bool same = !both || abs(hd - expect) < expect * 0.15 + 300.0;
                float motion = length((puv - vUV) * uViewport.xy);
                float keep = same ? 0.88 : mix(0.88, 0.4, smoothstep(1.0, 8.0, motion));
                if (tw.a < 0.98) keep = min(keep, 0.55); // it turns too fast for a long memory
                outCloud = mix(outCloud, hc, keep);
                if (both) outDist = mix(outDist, hd, same ? 0.5 : 0.5 * keep);
                else outDist = min(outDist, hd);
            }
        }
    }
}
