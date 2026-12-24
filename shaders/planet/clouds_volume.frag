// Volumetric clouds, ray marched through the cloud shell (radius uCloudR to
// uCloudR + uCloudThick) for one pixel of every small block; cloud_resolve.frag
// puts the full picture together over the frames. The weather cube map gives cover,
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
layout(location = 1) out float outDist; // metres to the cloud, 1e30 for none (negative: turning fast)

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
uniform float uJitter;        // 0..1, another every frame
uniform ivec2 uSub;           // the pixel of each block to look at ...
uniform int uBlock;           // ... of 2x2, 3x3 or 4x4
uniform vec3 uCloudOffset;    // accumulated wind drift of the clouds (body frame, m, wrapped)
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

// How high the clouds can reach in the weather last looked at (m; without bounds near a thunderstorm).
float tallest() { return gW.r > 0.02 && (gNoStorm || uStormOn == 0) ? uCloudThick * (cloudTop(gW.g) * 1.3 + 0.02 + 0.22 * smoothstep(0.2, 0.7, gW.b)) : 1e9; }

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
    gPrecipCover = max(W.r, smoothstep(0.1, 0.6, W.b)); // (heavy rain has its cloud overhead)
    float p = W.b;
    if (p < 0.03) return 0.0;
    // It rains from the cloud masses themselves: shafts hang under dense cloud.
    vec3 inCloud = src + up * (uCloudThick * (uStormOn == 1 ? 0.12 : 0.45 * cloudTop(W.g)));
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
#include "planet/high_volume.glsl"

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
    // The fog is a thin layer, often far away: stride through the clear air by how high
    // the ray is above it, then walk through it in steps of some metres of height.
    // (Even steps along the whole ray hit it or missed it by luck: speckled edges.)
    // The steps join up, and each is looked at in a random place.
    float next = 30.0, t1 = a;
    for (int i = 0; i < 64 && t1 < b; i++) {
        float dt = min(next, b - t1), t = t1 + dt * fract(jitter + float(i) * 0.618034);
        t1 += dt;
        vec3 pb = toBody * (ro + rd * t);
        float r = length(pb);
        vec4 o = oroAt(pb / r);
        float depth = o.b - (r - uAtmR); // under its top
        float steep = abs(dot(toBody * rd, pb / r)), hurry = 1.0 + 0.12 * max(float(i) - 28.0, 0.0);
        next = min(clamp(14.0 / max(steep, 0.02), 30.0, 350.0) + 0.008 * t, 20.0 + 0.35 * t) * hurry;
        if (o.a < 0.01) {
            next = max(next, (200.0 + 0.05 * t) * hurry);
            continue;
        }
        if (depth < -60.0) {
            next = clamp((-60.0 - depth) / (steep + 0.2) - (t1 - t), next, 4000.0 * hurry);
            continue;
        }
        // A ragged top, in slow heaps.
        float n = textureLod(uCloudNoise, (pb + gWind * 0.2) / 3200.0, max(log2(t * uPxAngle * 2.0 / 23.0), 0.0)).g;
        // (Known only around the camera: it thins out towards the end of that, or it would stop at an edge.)
        float d = o.a * smoothstep(-25.0, 45.0, depth + (n - 0.45) * 90.0) * smoothstep(88000.0, 35000.0, t);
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
    ivec2 fp = min(ivec2(gl_FragCoord.xy) * uBlock + uSub, ivec2(uViewport.xy) - 1);
    float dmin = texelFetch(uDepth, fp, 0).r;
    vec2 ndc = (vec2(fp) + 0.5) / uViewport.xy * 2.0 - 1.0;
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
    // A different jitter every frame; the blend over the frames averages them.
    float jitter = fract(interleavedGradientNoise(gl_FragCoord.xy) + uJitter);

    vec3 L = vec3(0.0);
    float T = 1.0;
    float wsum = 0.0, tsum = 0.0;
    if (t1 > t0) {
        // Strides grow with distance. Through clear air they are long; on meeting a
        // cloud the ray backs up and walks through it in fine steps, so clouds
        // close by keep their small billows.
        // (Starting anywhere within exactly two strides, or one of the double strides
        // through clear weather: any more or less, and some depths are looked at more
        // often than others, which shows as rings on a cloud deck seen from above.)
        // (From high above, not so far in that it might be past the tops of tall clouds.)
        float t = t0 + jitter * min(2.0 * clamp(t0 * 0.036, 45.0, 4000.0), r0 > Rt ? 0.08 * uCloudThick / max(abs(dot(ro + rd * t0, rd)) / Rt, 0.02) : 1e9);
        float unseen = 0.0; // how much of the last stride may have led through cloud
        int walk = 0; // fine steps left before striding again
        int lightAge = 0;
        float tLit = -1e9, unlit = 0.0; // where the light was last worked out, and how much cloud has shown since
        float thin = 1.0;               // longer steps through haze that hides little
        float tLook = -1e9; // where the weather was last looked up
        vec3 lit = vec3(0.0);
        for (int i = 0; i < uSteps && t < t1; i++) {
            // (Lengthening as the budget runs down, so that long shallow rays reach the
            // far clouds; where some ran out before, the edge between them was speckled.)
            float dt = (walk > 0 ? clamp(t * 0.024, 14.0, 4000.0) * thin : clamp(t * 0.036, 45.0, 4000.0)) * (1.0 + 0.09 * max(float(i) - 54.0, 0.0));
            vec3 p = ro + rd * t;
            float r = length(p);
            vec3 pb = toBody * p;
            // Seen steeply from afar, a stride could step right over clouds that are only a
            // kilometre thick: they would vanish on the way down to them, as the sheet that stands
            // for them farther off (cloud_far.glsl) gives way. So it depends on how tall they are
            // here (by the last look at the weather): first down to their tops, then a few to their
            // depth.
            float steep = dot(p, rd) / r, sink = max(abs(steep), 0.02);
            if (walk > 0 && tLook > 0.0) dt = min(dt, max(0.13 * tallest(), 40.0) / sink);
            float detail = 1.0 - smoothstep(15000.0, 60000.0, t);
            gWorn = 1.0 - detail;
            // (As sharp as the pixels, however long the steps: the jitter takes care of those.)
            gFoot = max(t * uPxAngle * 1.3, walk > 0 ? dt * 0.12 : dt * 0.3);
            // Beyond ~80 km the atmosphere pass takes over with the flat cloud layer
            // (a volume would only alias at that distance).
            // (Detail only ever takes cloud away: no need for it while still searching.)
            // (The weather changes over kilometres: looked up every few hundred metres,
            // never at the same distance for all rays, which would show as rings.)
            float d;
            if (t - tLook > 80.0 + 420.0 * fract(jitter * 7.13 + float(i) * 0.618034) || t < tLook) {
                d = cloudDensity(pb, r, walk > 0 ? detail : 0.0);
                // (Below the base or above the layer nothing has been looked up: taking that for the
                // weather on the way into a cloud, some rays missed the first few hundred metres of
                // it, and others lit it as if nothing stood above. It showed as stripes.)
                tLook = gLooked ? t : -1e9;
            } else {
                gKeepVig = true;
                gRain = gW.b;
                d = cloudShape(pb, r, gW, gBase, walk > 0 ? detail : 0.0);
                gKeepVig = false;
            }
            d *= 1.0 - smoothstep(80000.0, 300000.0, t);
            if (d < 0.002) {
                thin = 1.0;
                // Longer strides still where the weather has no cloud to run into.
                // (And between the billows of one.)
                float stride = dt * (walk == 0 ? (gClear > 0.5 ? 2.0 : 1.0) : 1.5);
                unseen = stride;
                float tall = walk == 0 && tLook > 0.0 ? tallest() : 1e9; // (tLook: just now, at the first step into the layer)
                if (tall < 1e8) {
                    float above = r - gBase - tall, part = 0.3 * tall / sink;
                    if (above > 0.0 && steep < 0.0) {
                        unseen = part * fract(jitter * 3.17 + float(i) * 0.618034);
                        stride = above / sink + unseen;
                        // (Not beyond where the weather may be another.)
                        if (stride > 9000.0) stride = unseen = 9000.0;
                    } else if (above <= 0.0) stride = unseen = min(stride, part);
                }
                t += stride;
                walk = max(walk - 1, 0);
                continue;
            }
            if (walk == 0) {
                walk = 7;
                t = max(t - unseen * (0.5 + 0.5 * fract(jitter * 5.71 + 0.31)), t0);
                continue;
            }
            walk = 4;
            // Raining clouds are denser and darker underneath.
            float rain = gRain;
            float sigma = d * uDensity * (1.0 + 1.5 * rain);
            vec3 up = p / r;
            // (Light changes slowly inside: worked out at every other step.)
            bool relight = lightAge <= 0 && (unlit > 0.03 || t - tLit > 150.0 + 0.03 * t);
            lightAge = relight ? (T < 0.35 || t > 30000.0 ? 3 : T < 0.7 || t > 12000.0 ? 2 : 1) : lightAge - 1;
            if (relight) {
                tLit = t;
                unlit = 0.0;
                bool noStorm = gNoStorm;
                gNoStorm = false; // (there may be one between here and the sun)
                // Optical depth towards the sun (coarse density, growing steps, the
                // weather taken as constant over those few kilometres).
                float od = 0.0;
                bool brief = t > (gStorm > 0.5 ? 70000.0 : 40000.0) || T < 0.25; // far away or deep inside: fewer, longer steps
                float ls = mix(4000.0, uCloudThick, max(smoothstep(0.6, 0.95, gW.g), gStorm)) * (brief ? 0.1 : 0.06), grow = brief ? 3.0 : 2.7;
                int NL = brief ? 2 : 3;
                // (Far off, in steps of another length for every look: evened out over the frames,
                // where the same ones would draw contour lines on the tops.)
                ls *= mix(1.0, 0.12 + 0.75 * fract(jitter * 9.31 + 0.17), gWorn);
                // (With the long steps far off, the first look inside is on average half a step under
                // the surface, where it is dark; but the surface is what one sees.)
                vec3 q = pb - toBody * rd * (smoothstep(80.0, 260.0, dt) * T * max(0.85 * dt - 0.7 / sigma, 0.0));
                float inStorm = gStorm;
                vec4 Ws = gW;
                float Bs = gBase;
                // Close by, the first step is short and sees the billows themselves, so that
                // each one is lit on one side and shades the next.
                // (Storms show theirs from farther away.)
                float near = 1.0 - mix(smoothstep(9000.0, 22000.0, t), smoothstep(25000.0, 60000.0, t), gStorm);
                if (!brief && near > 0.0) ls *= mix(1.0, 0.45, near);
                gKeepVig = true;
                for (int k = 0; k < NL; k++) {
                    q += sunB * ls;
                    od += cloudShape(q, length(q), Ws, Bs, k == 0 && !brief ? 0.9 * near : 0.0) * ls;
                    ls *= grow;
                }
                od *= uDensity;
                float hf = clamp((r - Bs) / uCloudThick / mix(cloudTop(Ws.g), 0.8, inStorm), 0.0, 1.0);
                // How much sky a place sees: hollows between billows are darker, and blue.
                float open = 1.0;
                if (t < 25000.0 || (inStorm > 0.5 && !brief)) open = mix(1.0, 0.42, smoothstep(0.0, 0.7, cloudShape(pb + up * mix(140.0, 420.0, hf), r + mix(140.0, 420.0, hf), Ws, Bs, 0.0)));
                gKeepVig = false;
                gNoStorm = noStorm;
                float mu = dot(up, uSunDir);
                vec3 Tsun = uHasAtm == 1 ? transmittanceToTop(r, mu) : vec3(1.0);
                Tsun *= smoothstep(-0.1, 0.05, mu);
                // Light scattered once, then again and again: each time less is lost on the
                // way in, and it comes from all sides more evenly.
                float direct = ph0 * exp(-od) + 0.55 * ph1 * exp(-od * 0.42) + 0.3 * mix(ph1, ph2, 0.6) * exp(-od * 0.17) + 0.17 * ph2 * exp(-od * 0.06);
                // Thin parts facing the sun have scattered little of it yet: they stay
                // darker than the bright heart, except against the light, where they glow.
                float powder = mix(1.0 - exp(-sigma * 160.0 - od * 1.5), 1.0, max(0.35 + 0.5 * max(cosT, 0.0), 0.7 * gWorn)); // (not where the billows, and so the edges, are but averages)
                // Sky light on the tops; inside and underneath, light that has scattered
                // many times is grey.
                vec3 amb = (mix(overcastAmbient(r, mu), skyAmbient(r, mu), 0.3 + 0.5 * hf) * mix(mix(0.5, 0.26, inStorm), 1.05, hf) * open + vec3(0.002) * smoothstep(-0.1, 0.1, mu)) *
                           (1.0 - 0.4 * rain);
                // Sunlit ground throws a little warm light up at the undersides.
                amb += vec3(0.11, 0.105, 0.075) * Tsun * max(mu, 0.0) / PI * (1.0 - hf) * (1.0 - 0.75 * smoothstep(0.4, 0.95, Ws.r));
                lit = uCloudColor * (Tsun * direct * powder * 2.7 + amb);
            }
            vec3 S = lit;
            // Lightning: storm cells light up from inside.
            for (int f = 0; f < uFlashCount; f++) {
                float fd = length(pb - uFlashes[f].xyz);
                S += vec3(0.75, 0.8, 1.0) * uFlashes[f].w * exp(-fd / 3000.0);
            }
            float stepT = exp(-sigma * dt);
            L += T * S * (1.0 - stepT);
            wsum += T * (1.0 - stepT);
            tsum += T * (1.0 - stepT) * t;
            unlit += T * (1.0 - stepT);
            thin = 1.0 + 0.8 * smoothstep(0.12, 0.03, sigma * dt);
            T *= stepT;
            if (T < 0.035) break;
            t += dt;
        }
        // What was not walked to its end is opaque: a trace of the glare of the sun on the
        // sea would still shine through it, as a grainy patch.
        float rest = max(T - 0.035, 0.0) / 0.965;
        L *= (1.0 - rest) / max(1.0 - T, 1e-4);
        T = rest;
    }

    // The layers above, where they are close enough to have depth.
    for (int k = 0; k < 2; k++) {
        if (uHasHigh == 0 || uHighNear[k] <= 0.0) continue;
        float tH;
        vec4 h = marchHigh(k, ro, rd, tStop, toBody, jitter, tH);
        if (h.a > 0.999) continue;
        bool front = wsum < 1e-4 || tH < tsum / wsum;
        L = front ? h.rgb + h.a * L : L + T * h.rgb;
        wsum = front ? (1.0 - h.a) + h.a * wsum : wsum + T * (1.0 - h.a);
        tsum = front ? (1.0 - h.a) * tH + h.a * tsum : tsum + T * (1.0 - h.a) * tH;
        T *= h.a;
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
    // From above the base the clouds are in front of all this, and may hide it.
    bool hidden = T < 0.002 && r0 > Rb + uCloudLift;
    if (hidden) tw = vec4(0.0, 0.0, 0.0, 1.0);
    if (precip && !hidden) {
        // (Short looks, at the ground nearby, need few steps.)
        int NP = int(mix(6.0, 22.0, smoothstep(1500.0, 40000.0, p1 - p0)));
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
    if (uFogOn == 1 && !hidden) {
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
    if (tw.a < 0.98 && outDist < 1e29) outDist = -outDist; // (it turns: cloud_resolve.frag should not dwell on it)
}
