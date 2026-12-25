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
layout(location = 2) out vec4 outGlow;  // light of lightning, and opacity (apart from the rest, which is put together over many frames: flashes would leave a shadow of themselves in it)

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
#include "planet/lightning.glsl"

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

#include "planet/cloud_field.glsl"
uniform sampler3D uField;             // see cloud_grid.comp
uniform sampler2DArray uFieldColumn;
uniform sampler3D uFieldLight;        // see cloud_light.comp
uniform sampler2DArray uFieldReach;   // see cloud_reach.comp

vec4 gColumn = vec4(0.0); // of the last place looked at: base above uCloudR, type, rain, how high the clouds reach
float gAlt = 0.0;         // its height above the base
float gT = 0.0;           // how far from the camera we are: this decides which box to use
float gNear = 1.0;        // rain takes one box or the other, by chance

// Weather of a column (for rain); false: outside of all boxes.
bool columnAt(vec3 dirB, out int box, out vec2 q, out vec4 C) {
    float next;
    box = fieldBox(gT, next);
    if (next > gNear) box++;
    C = vec4(0.0);
    if (!fieldPlace(box, dirB, uCloudR, q)) return false;
    C = textureLod(uFieldColumn, vec3(q * 0.5 + 0.5, float(box)), 0.0);
    return true;
}

// The clouds in one box: weather of the column, height above its base, body.
bool bodyIn(int box, vec3 dirB, float r, out vec4 C, out float alt, out vec4 B) {
    vec2 q;
    B = C = vec4(0.0);
    alt = 0.0;
    if (!fieldPlace(box, dirB, uCloudR, q)) return false;
    C = textureLod(uFieldColumn, vec3(q * 0.5 + 0.5, float(box)), 0.0);
    alt = r - uCloudR - C.r;
    if (alt > 0.0 && alt <= C.a) B = textureLod(uField, fieldUV(box, q, alt / uCloudThick), 0.0);
    return true;
}

// The body of the clouds at a place (see cloudBody()).
bool gInside = false;     // it is in a box
vec4 bodyHere(vec3 pb, float r) {
    float next;
    int box = fieldBox(gT, next);
    vec4 B;
    gInside = bodyIn(box, pb / r, r, gColumn, gAlt, B);
    if (next > 0.0) {
        float alt;
        vec4 C, D;
        if (bodyIn(box + 1, pb / r, r, C, alt, D)) {
            B = mix(B, D, next);
            gColumn = mix(gColumn, C, next);
            gAlt = mix(gAlt, alt, next);
        }
    }
    return B;
}

// How far a ray that climbs by so much a metre can go on from there without meeting any cloud (m).
float wayIn(int box, vec3 dirB, float r, float climb) {
    vec2 q;
    if (!fieldPlace(box, dirB, uCloudR, q)) return 0.0;
    vec4 top = texelFetch(uFieldReach, ivec3(ivec2((q * 0.5 + 0.5) * FIELD_N * 0.5), box), 0);
    vec4 over = r - uCloudR - top, way = FIELD_REACH * (uFieldHalf[box] / max(sqrt(max(1.0 - climb * climb, 0.0)), 0.02));
    // (A ray that sinks may also come down on the clouds before that.)
    if (climb < 0.0) way = min(way, over / max(-climb, 1e-4));
    way *= step(0.0, over);
    return max(max(way.x, way.y), max(way.z, way.w));
}
float freeWay(vec3 dirB, float r, float climb) {
    float next;
    int box = fieldBox(gT, next);
    float way = wayIn(box, dirB, r, climb), melt = FIELD_MELT.x * uFieldHalf[box] - gT;
    // (Where the next box shows, there must be none in that either.)
    if (box < FIELD_BOXES - 1 && way > melt) way = max(min(way, wayIn(box + 1, dirB, r, climb)), melt);
    return way;
}

// Optical depth to the sun, and to the sky above.
vec2 lightIn(int box, vec3 pb, float r) {
    vec2 q;
    if (!fieldPlace(box, pb / r, uCloudR, q)) return vec2(1.0);
    float base = textureLod(uFieldColumn, vec3(q * 0.5 + 0.5, float(box)), 0.0).r;
    vec3 uv = fieldUV(box, q, (r - uCloudR - base) / uCloudThick);
    // (Coarser than the bodies: keep half a cell away from the next box in the stack.)
    float z = uv.z * 3.0 - float(box);
    uv.z = (clamp(z, 0.5 / 32.0, 1.0 - 0.5 / 32.0) + float(box)) / 3.0;
    return textureLod(uFieldLight, uv, 0.0).rg;
}
vec2 lightHere(vec3 pb) {
    float r = length(pb), next;
    int box = fieldBox(gT, next);
    vec2 l = lightIn(box, pb, r);
    if (next > 0.0) l = mix(l, lightIn(box + 1, pb, r), next);
    return -FIELD_DIM * log(max(l, vec2(0.05)));
}

// Light scattered towards the eye by cloud with od of cloud before the sun and sky of it overhead.
vec3 cloudLight(vec3 p, vec3 pb, float r, vec3 up, float od, float sky, float sigma, float hf, float crease, float rain, float cosT, float ph0, float ph1, float ph2) {
    float mu = dot(up, uSunDir);
    vec3 Tsun = uHasAtm == 1 ? transmittanceToTop(r, mu) : vec3(1.0);
    Tsun *= smoothstep(-0.1, 0.05, mu);
    // Light scattered once, then again and again: each time less is lost on the way in, and it
    // comes from all sides more evenly.
    float direct = ph0 * exp(-od) + 0.55 * ph1 * exp(-od * 0.4) + 0.3 * mix(ph1, ph2, 0.6) * exp(-od * 0.14) + 0.2 * ph2 * exp(-od * 0.04);
    // Thin parts facing the sun have scattered little of it yet: they stay darker than the bright
    // heart, except against the light, where they glow.
    float powder = mix(1.0 - 0.5 * exp(-sigma * 160.0 - od * 1.5), 1.0, max(0.4 + 0.5 * max(cosT, 0.0), 0.7 * gWorn));
    // Into the creases between the billows comes less light from anywhere.
    float knob = 1.0 - smoothstep(0.35, 0.85, crease);
    direct *= powder * mix(0.66, 1.1, knob);
    // The sky: blue on what is open to it, grey and dim where cloud lies on top.
    float open = exp(-0.22 * sky);
    vec3 amb = mix(overcastAmbient(r, mu) * 0.55, skyAmbient(r, mu) * 0.95, open) * mix(0.32, 1.0, open) * mix(0.62, 1.08, knob);
    amb += vec3(0.0015) * smoothstep(-0.1, 0.1, mu);
    amb *= 1.0 - 0.4 * rain;
    // Sunlit ground throws a little warm light up at the undersides.
    amb += vec3(0.10, 0.095, 0.07) * Tsun * max(mu, 0.0) / PI * (1.0 - hf) * (0.35 + 0.65 * open);
    return uCloudColor * (Tsun * direct * 2.2 + amb);
}

// Lightning, from inside: rays traced from the flashes through the clouds.
vec3 flashLight(vec3 pb) {
    float S = 0.0;
    int n = uFlashCount + uBoltCount;
    for (int f = 0; f < n; f++) {
        // (Of a bolt, what lies in its upper half: that is what the clouds see best.)
        bool bolt = f >= uFlashCount;
        vec4 at = bolt ? uBolts[(f - uFlashCount) * 4 + 1] * vec4(1.0, 1.0, 1.0, 4.0) : uFlashes[f];
        vec3 to = at.xyz - pb;
        float D = length(to), od = 0.0;
        if (bolt || f < 3) {
            for (int k = 0; k < 8; k++) {
                float a = float(k) / 8.0, b = float(k + 1) / 8.0;
                vec3 q = pb + to * (0.5 * (a + b));
                vec4 B = bodyHere(q, length(q));
                od += max(B.x - 0.3, 0.0) * 1.4 * B.w * (b - a) * D * uDensity;
            }
        } else od = D * 0.004;
        // (Most of it has been scattered many times on its way.)
        float x = D / 1100.0;
        S += at.w * (bolt ? 0.6 / (0.15 + x * x) : 7.0 / (1.0 + x * x)) * (0.4 * exp(-0.5 * od) + 0.6 / (1.0 + 0.2 * od));
    }
    return uFlashCol * S;
}

// Rain or snow below the cloud base. The precipitation at a point left the
// base below/fall seconds earlier, upwind: look the weather up there, which
// slants the shafts with the wind, and take the curtain texture from there too,
// so it streaks along the fall lines.
float gPrecipCover = 0.0;
float precipDensity(vec3 pb, float r) {
    int box;
    vec2 q;
    vec4 C;
    if (!columnAt(pb / r, box, q, C)) return 0.0;
    float base = uCloudR + C.r, below = base - r;
    if (below <= 0.0) return 0.0;
    vec3 up = pb / r;
    vec3 src = pb + up * below - uRainWindB * (below / uRainFall);
    bool known = columnAt(normalize(src), box, q, C);
    float p = C.b;
    gPrecipCover = smoothstep(0.1, 0.6, p); // (heavy rain has its cloud overhead)
    if (p < 0.03 || !known) return 0.0;
    // It rains from the cloud masses themselves: shafts hang under dense cloud.
    float cd = max(textureLod(uField, fieldUV(box, q, 0.35 * C.a / uCloudThick), 0.0).r - 0.25, 0.0) * 1.3;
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
#include "planet/cloud_deep.glsl"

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
    outCloud = vec4(0.0, 0.0, 0.0, 1.0);
    outDist = 1e30;
    outGlow = vec4(0.0);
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
    float d0 = t0, d1 = min(t1, tStop); // (the same for the clouds farther off)
    t1 = min(min(t1, tStop), 145000.0);
    if (uFieldOn == 0) t1 = t0;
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

    gNear = 0.05 + 0.9 * fract(jitter * 7.13 + 0.37);
    vec3 L = vec3(0.0), G = vec3(0.0); // (G: of lightning)
    bool storm = uFlashCount + uBoltCount > 0;
    float T = 1.0;
    float wsum = 0.0, tsum = 0.0;
    if (t1 > t0) {
        // Clear air is crossed in long strides, longer the farther off, and where the clouds do not
        // reach up that far, right down to their tops; through a cloud it goes in short steps.
        float cosE = dot(ro + rd * t0, rd) / length(ro + rd * t0), down = -dot(ro, rd) / r0;
        float t = t0 + jitter * min(clamp(t0 * 0.04, 60.0, 4000.0), r0 > Rt ? 0.06 * uCloudThick / max(abs(cosE), 0.02) : 1e9);
        float unseen = 0.0, tLit = -1e9, unlit = 0.0;
        int walk = 0, age = 0;  // fine steps left; steps since the light was worked out
        bool empty = true;      // no cloud at the last look
        vec3 lit = vec3(0.0), glow = vec3(0.0);
        float shine = 1.0;
        for (int i = 0; i < uSteps && t < t1; i++) {
            float late = 1.0 + 0.07 * max(float(i) - 90.0, 0.0); // (as the budget runs down)
            vec3 p = ro + rd * t;
            float r = length(p), sink = max(abs(dot(p, rd)) / r, 0.02);
            vec3 pb = toBody * p;
            gFoot = t * uPxAngle * 1.3;
            float detail = 1.0 - smoothstep(45000.0, 120000.0, t);
            gWorn = 1.0 - detail;
            gT = t;
            vec4 B = bodyHere(pb, r);
            float tall = gColumn.a;
            float dt = min(clamp(t * 0.016, 14.0, 3000.0), max(0.11 * tall, 35.0) / sink) * late;
            float d = B.x > 0.1 ? cloudCarved(B, pb, gAlt, detail) : 0.0;
            d *= cloudVolume(t, down);
            if (d < 0.002) {
                empty = true;
                float stride = clamp(t * 0.036, 50.0, 4000.0) * late, melt;
                int box = fieldBox(t, melt);
                if (!gInside) stride *= 2.0;
                else {
                    // As far as there is no cloud in reach; near one in steps that cannot miss it.
                    float way = walk > 0 && B.x > 0.1 ? 0.0 : freeWay(pb / r, r, dot(p, rd) / r);
                    if (way > stride) {
                        walk = 0;
                        unseen = 0.0;
                        t += way * (0.9 + 0.1 * fract(jitter * 3.17 + float(i) * 0.618034));
                        continue;
                    }
                    if (walk > 0) stride = dt * (B.x > 0.1 ? 0.6 : 1.5), walk--;
                    else stride = min(min(stride, uFieldHalf[box] / 128.0 * late), max(0.22 * tall / sink, 50.0));
                }
                unseen = stride;
                t += stride;
                continue;
            }
            if (walk == 0) {
                walk = 6;
                t = max(t - unseen * (0.5 + 0.5 * fract(jitter * 5.71 + 0.31)), t0);
                empty = true;
                unseen = 0.0;
                continue;
            }
            walk = 5;
            if (empty && dt * d * uDensity > 0.7) {
                // Just inside: find the way back to where the cloud begins, or every ray would meet
                // it at another depth, and its surface be a fur of grains.
                float lo = max(t - dt * 1.5, t0), hi = t;
                for (int k = 0; k < 4; k++) {
                    float m = 0.5 * (lo + hi);
                    vec3 q = toBody * (ro + rd * m);
                    gT = m;
                    vec4 Bm = bodyHere(q, length(q));
                    float dm = Bm.x > 0.1 ? cloudCarved(Bm, q, gAlt, detail) : 0.0;
                    if (dm > 0.03) hi = m, d = dm, B = Bm;
                    else lo = m;
                }
                t = gT = hi;
                p = ro + rd * t;
                r = length(p);
                pb = toBody * p;
                d = max(cloudCarved(bodyHere(pb, r), pb, gAlt, detail), 0.03) * cloudVolume(t, down);
            }
            empty = false;
            // Raining clouds are denser and darker underneath.
            float rain = gColumn.b, sigma = d * uDensity * (1.0 + 1.5 * rain);
            vec3 up = p / r;
            if (age <= 0 && (unlit > 0.025 || t - tLit > 60.0 + 0.02 * t)) {
                tLit = t;
                unlit = 0.0;
                age = T < 0.3 ? 2 : t > 15000.0 || T < 0.6 ? 1 : 0;
                float crease = gCrease, hf = clamp(gAlt / max(tall, 100.0), 0.0, 1.0), cover = gColumn.a;
                // How much cloud the sun has to get through: near by with every billow, farther on
                // from the field, where rays have been traced to it.
                float reach = clamp(0.018 * t, 90.0, 1200.0), od = 0.0;
                vec2 field = lightHere(pb + sunB * reach);
                od = field.x;
                int NL = T < 0.25 ? 1 : t < 20000.0 ? 4 : t < 60000.0 ? 3 : 2;
                float s0 = 0.0;
                for (int k = 0; k < NL; k++) {
                    float f = float(k + 1) / float(NL), s1 = reach * f * f, ds = s1 - s0;
                    vec3 q = pb + sunB * (s0 + 0.5 * ds);
                    vec4 Bq = bodyHere(q, length(q));
                    if (Bq.x > 0.1) od += cloudCarved(Bq, q, gAlt, detail) * ds * uDensity;
                    s0 = s1;
                }
                lit = cloudLight(p, pb, r, up, od, lightHere(pb).y, sigma, hf, crease, rain, cosT, ph0, ph1, ph2);
                if (T > 0.35) shine = shineHere(pb, t, down); // (what lies deeper hardly counts)
                lit *= shineLight(shine);
                if (storm) glow = flashLight(pb);
            } else age--;
            float stepT = exp(-sigma * shineOpaque(shine) * dt);
            L += T * lit * (1.0 - stepT);
            if (storm) G += T * glow * (1.0 - stepT);
            wsum += T * (1.0 - stepT);
            tsum += T * (1.0 - stepT) * t;
            unlit += T * (1.0 - stepT);
            T *= stepT;
            if (T < 0.03) break;
            t += dt;
        }
        // What was not walked to its end is opaque: a trace of the glare of the sun on the
        // sea would still shine through it, as a grainy patch.
        float rest = max(T - 0.03, 0.0) / 0.97;
        L *= (1.0 - rest) / max(1.0 - T, 1e-4);
        G *= (1.0 - rest) / max(1.0 - T, 1e-4);
        T = rest;
    }
    // Those farther off.
    float dropped = -dot(ro, rd) / r0;
    if (uFieldOn == 1) d0 = max(d0, 85000.0 * mix(1.0, 0.55, smoothstep(0.04, 0.3, dropped))); // (see cloudVolume())
    if (d1 > d0 && T > 0.02) {
        float tD;
        vec4 far = marchDeep(ro, rd, d0, d1, dropped, toBody, sunB, jitter, cosT, ph0, ph1, ph2, tD);
        if (far.a < 0.999) {
            L += T * far.rgb;
            wsum += T * (1.0 - far.a);
            tsum += T * (1.0 - far.a) * tD;
            T *= far.a;
        }
    }

    // The layers above, where they are close enough to have depth.
    for (int k = 0; k < 2; k++) {
        if (uHasHigh == 0 || uHighNear[k] <= 0.0) continue;
        // (What of them is before the other clouds on this ray, and what behind.)
        float tM = wsum > 1e-4 ? tsum / wsum : 1e30, tF, tB;
        vec4 f, h = vec4(0.0, 0.0, 0.0, 1.0);
        f = marchHigh(k, ro, rd, 0.0, min(tStop, tM), toBody, jitter, ph0, ph1, ph2, tF);
        if (tM < 1e29 && T > 0.02) h = marchHigh(k, ro, rd, tM, tStop, toBody, jitter, ph0, ph1, ph2, tB);
        if (h.a < 0.999) {
            L += T * h.rgb;
            wsum += T * (1.0 - h.a);
            tsum += T * (1.0 - h.a) * tB;
            T *= h.a;
        }
        if (f.a < 0.999) {
            L = f.rgb + f.a * L;
            G *= f.a;
            wsum = (1.0 - f.a) + f.a * wsum;
            tsum = (1.0 - f.a) * tF + f.a * tsum;
            T *= f.a;
        }
    }

    // Rain and snow shafts: grey (rain) or whitish (snow) veils lit by what gets
    // through the clouds above, reducing visibility with distance.
    vec3 Lp = vec3(0.0), Gp = vec3(0.0);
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
            gT = t;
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
            if (storm) Gp += Tp * albedo * uFlashCol * flashAt(pb) * 0.1 * (1.0 - stepT);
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
            if (storm) {
                vec3 g = uFlashCol * flashAt(toBody * (ro + rd * min(tF, 60000.0))) * 0.1 * (1.0 - fog.a);
                Gp = front ? g + fog.a * Gp : Gp + Tp * g;
            }
            wp = front ? (1.0 - fog.a) + fog.a * wp : wp + Tp * (1.0 - fog.a);
            tp = front ? (1.0 - fog.a) * tF + fog.a * tp : tp + Tp * (1.0 - fog.a) * tF;
            Tp *= fog.a;
        }
    }
    // Combine in viewing order: below the base the shafts are in front of the
    // clouds, from above they are behind them.
    int box0;
    vec2 q0;
    vec4 C0;
    gT = 0.0;
    columnAt(toBody * (ro / r0), box0, q0, C0);
    if (r0 < uCloudR + C0.r) {
        L = Lp + Tp * L;
        G = Gp + Tp * G;
        wsum = wp + Tp * wsum;
        tsum = tp + Tp * tsum;
        T = Tp * T;
    } else {
        L = L + T * Lp;
        G = G + T * Gp;
        wsum = wsum + T * wp;
        tsum = tsum + T * tp;
        T = T * Tp;
    }
    // Shadows of clouds on the ground far off: as much less of it to be seen.
    if (T > 0.02 && tStop < 1e29) {
        vec3 g = toBody * (ro + rd * tStop);
        float high = length(g) - uAtmR;
        if (high > -8000.0 && high < 15000.0) {
            float shade = shadeOnGround(g, sunB, tStop);
            wsum += T * (1.0 - shade);
            tsum += T * (1.0 - shade) * tStop * 0.998;
            T *= shade;
        }
    }
    if (wsum > 1e-4) outDist = tsum / wsum;
    outCloud = vec4(L, T);
    outGlow = vec4(min(G, vec3(1e3)), 1.0 - T);
    if (tw.a < 0.98 && outDist < 1e29) outDist = -outDist; // (it turns: cloud_resolve.frag should not dwell on it)
}
