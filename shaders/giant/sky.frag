// The sky of a giant from close by and from within, ray marched for one pixel of every small block
// (planet/cloud_resolve.frag puts the picture together): gas, two layers of cloud, thunderstorms.
// Light is for unit sunlight.
#include "common/common.glsl"
#include "planet/shadows.glsl"
#include "giant/sky.glsl"

in vec2 vUV;
layout(location = 0) out vec4 outCloud; // light, transmittance
layout(location = 1) out float outDist; // metres to the clouds, 1e30 for none
layout(location = 2) out vec4 outGlow;  // light of lightning, opacity

uniform ivec2 uSub;
uniform int uBlock;
uniform float uJitter, uPxAngle;
uniform bool uFast;          // the clouds change so quickly that the pictures before are soon out of date
uniform float uH0;           // height of the camera (km)
uniform vec3 uUp, uSunDir;   // world
uniform mat3 uToBody;
uniform vec3 uCamB;          // the camera from the planet's centre (body frame, km)
uniform vec3 uRingShine;     // light of the rings on a level place
uniform float uSheetFrom;    // from how far on the clouds are drawn as a surface (uU)
uniform int uFlashCount;
uniform vec4 uFlashes[4];    // from the camera (body frame, km), strength

float hg(float c, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(max(1.0 + g2 - 2.0 * g * c, 1e-4), 1.5));
}

vec3 L = vec3(0.0), G = vec3(0.0), T = vec3(1.0);
float wsum = 0.0, tsum = 0.0, cosT = 0.0;

// Gas and haze over a stretch of the ray; shade: how much of the sun clouds overhead leave.
void gas(float t0, float t1, float mu, vec3 rdB, float shade) {
    if (t1 <= t0) return;
    float t = 0.5 * (t0 + t1), h = heightAt(uH0, mu, t), thin = exp(-h / uGasH);
    vec3 pB = uCamB + rdB * t;
    float muS = dot(normalize(pB), uSunB);
    gSun = sunLeft(pB);
    vec3 R = uGasR * thin, M = uGasM * thin * thin, ext = R + M * 1.1 + uGasO * thin;
    // Under the clouds the air is full of brown haze, thicker and thicker the deeper.
    float mist = 0.0005 / uCell * exp(clamp((BASE + 0.1 - h / uU) / 0.6, -6.0, 6.0));
    vec3 mistCol = vec3(0.85, 0.62, 0.42);
    vec3 sun = sunDown(h, muS) * shade, sky = skyLight(max(h, -uGasH), muS);
    float pR = 3.0 / (16.0 * PI) * (1.0 + cosT * cosT), pM = mix(hg(cosT, 0.7), 1.0 / (4.0 * PI), 0.4);
    vec3 S = R * (sun * pR + sky * 0.35) + M * (sun * pM + sky * 0.35) + mist * mistCol * (sun * 0.1 + sky * mix(0.4, 0.8, shade));
    ext += mist;
    vec3 st = exp(-ext * (t1 - t0));
    L += T * S * (1.0 - st) / max(ext, vec3(1e-9));
    T *= st;
}

vec3 cloudLit(float h, float muS, float od, float open, vec3 tint, float crease, float ph0, float ph1) {
    float direct = ph0 * exp(-od) + 0.55 * ph1 * exp(-od * 0.4) + 0.045 * exp(-od * 0.14) + 0.02 * exp(-od * 0.04);
    float knob = 1.0 - smoothstep(0.35, 0.85, crease);
    direct *= mix(0.68, 1.1, knob);
    vec3 sky = skyLight(max(h, -uGasH), muS);
    vec3 amb = mix(vec3(dot(sky, vec3(0.3, 0.5, 0.2))) * vec3(1.0, 0.86, 0.7) * 0.4, sky, open) * mix(0.35, 1.05, open) * mix(0.65, 1.08, knob);
    return tint * (sunDown(h, muS) * direct * 2.3 + amb + uRingShine * (open * open * mix(0.45, 1.15, knob) / PI));
}

// The aurora: curtains in a ring round each pole, high over the clouds.
uniform float uWall;         // seconds
float tn3(vec3 p) { return textureLod(uCloudNoise, p / 4.0, 0.0).r * 2.0 - 1.0; }
void aurora(float t, vec3 rdB, float slant) {
    vec3 d = normalize(uCamB + rdB * t);
    float colat = acos(min(abs(d.z), 1.0));
    if (colat > 0.45) return;
    float lon = atan(d.y, d.x), night = smoothstep(0.05, -0.15, dot(d, uSunB));
    vec2 e = vec2(cos(lon), sin(lon));
    // (Bands within the ring that fold and wander.)
    float fold = tn3(vec3(e * 1.6, uWall * 0.004)) * 0.02 + tn3(vec3(e * 6.0, uWall * 0.013)) * 0.006, x = (colat - 0.28 + fold) / 0.035;
    float band = exp(-x * x) * (0.25 + 0.75 * pow(0.5 + 0.5 * cos(x * 9.0 + 3.0 * tn3(vec3(e * 3.0, uWall * 0.01 + 5.0))), 5.0));
    band *= 0.4 + 0.6 * smoothstep(-0.4, 0.5, tn3(vec3(e * 1.1, uWall * 0.02 + 9.0)));
    L += T * vec3(0.55, 0.35, 1.0) * 1.1e-4 * band * night / max(slant, 0.12);
}

// How much of the sun the clouds overhead leave the haze: light finds its way round them over some
// tens of kilometres, as far as the texels of the widest map. (By the clouds right above it, the haze
// stood in upright stripes at the horizon.)
float dimmed(float cover, float hh) { return mix(1.0, 0.14, smoothstep(0.35, 0.95, cover) * smoothstep(-0.1, -0.9, hh)); }
float coverAround(vec3 pB) {
    vec2 q;
    return inMap(LEVELS - 1, pB, q) ? textureLod(uMapA, vec3(q * 0.5 + 0.5, float(uMapLayer[LEVELS - 1])), 0.0).a : 0.5;
}

void main() {
    outCloud = vec4(0.0, 0.0, 0.0, 1.0);
    outDist = 1e30;
    outGlow = vec4(0.0);
    ivec2 fp = min(ivec2(gl_FragCoord.xy) * uBlock + uSub, ivec2(uViewport.xy) - 1);
    vec3 rd = rayDirFromNdc((vec2(fp) + 0.5) / uViewport.xy * 2.0 - 1.0), rdB = uToBody * rd;
    float mu = dot(rd, uUp), jitter = fract(interleavedGradientNoise(gl_FragCoord.xy) + uJitter);
    cosT = dot(rd, uSunDir);
    float ph0 = mix(hg(cosT, 0.72), hg(cosT, -0.2), 0.4), ph1 = mix(hg(cosT, 0.4), hg(cosT, -0.1), 0.4);
    vec2 air = crossing(uH0, mu, 7.0 * uGasH), roof = crossing(uH0, mu, ROOF * uU), deep = crossing(uH0, mu, (DEEP - 0.35) * uU), top = crossing(uH0, mu, 0.0);
    if (air.y <= 0.0 || air.y < air.x) return;
    float tIn = max(air.x, 0.0), tEnd = air.y;
    bool under = uH0 < (DEEP - 0.35) * uU;
    if (!under && deep.x > 0.0 && deep.x < 1e8) tEnd = min(tEnd, deep.x);
    // Far off the clouds are a surface, the same that one sees of the globe from afar. (Little by little, as
    // one gets nearer, more of the rays find the clouds themselves there.)
    float far = uSheetFrom * uU * (1.0 + 0.85 * fract(jitter * 5.31));
    bool sheet = uH0 > 0.0 && top.x > far && top.x < 1e8;
    float tCloud = uH0 > ROOF * uU ? roof.x : 0.0, tOut = min(uH0 > ROOF * uU ? 1e9 : max(roof.y, 0.0), tEnd);
    if (uH0 > ROOF * uU && (roof.x <= 0.0 || roof.x > 1e8)) tCloud = 1e9;
    if (sheet) tCloud = top.x, tOut = top.x;
    if (tCloud > tEnd) tCloud = tEnd;
    vec2 high = crossing(uH0, mu, 9.0 * uU);
    if (high.x > 0.0 && high.x < 1e8 && (deep.x <= 0.0 || high.x < deep.x)) aurora(high.x, rdB, abs(dot(normalize(uCamB + rdB * high.x), rdB)));
    // Down to where the clouds begin.
    for (int i = 0; i < 8; i++) {
        float a = float(i) / 8.0, b = float(i + 1) / 8.0;
        gas(mix(tIn, tCloud, 1.0 - (1.0 - a) * (1.0 - a)), mix(tIn, tCloud, 1.0 - (1.0 - b) * (1.0 - b)), mu, rdB, 1.0);
    }
    float t = max(tCloud, tIn), clear = 1.0;
    bool empty = true;
    int walk = 0;
    if (!sheet)
        for (int i = 0; i < 120 && t < tOut; i++) {
            vec3 pB = uCamB + rdB * t;
            float h = heightAt(uH0, mu, t), hh = h / uU, r = uR + h, sink = (uH0 + uR) * mu + t; // (r times how steeply it climbs)
            sink /= r;
            Face P = placeAt(pB);
            float foot = max(t * uPxAngle * 1.3, 0.001), late = 1.0 + 0.08 * max(float(i) - 75.0, 0.0);
            float roofHere = P.tower > 0.02 ? 1.85 : P.anvil > 0.02 ? 1.7 : max(P.lift, 0.0) * 0.75 + 0.75;
            gVert = pB / r;
            gSun = sunLeft(pB);
            float dt = clamp(t * 0.011, 0.12 * uCell, max(7.0 * uCell, t * 0.008)) * late;
            const bool lid = P.anvil > 0.02 && hh > 1.1 && hh < 1.75; // (a storm's lid is thin: some steps through it at least)
            if (lid) dt = min(dt, 0.07 * uU / max(abs(sink), 0.05));
            float shade = dimmed(P.cover, hh);
            // The lower deck: rolling brown cloud, thicker and darker the deeper one sinks into it.
            float over = 9.0; // how far above it (uU)
            if (hh < DEEP + 0.6) {
                vec3 p = pB + uPat - uCamB;
                vec4 n = cn(p + uEvo[1] + 190.0, 344.0, foot), n2 = cn(p + uEvo[0], 64.0, foot), n3 = cn(p + uEvo[2], 24.0, foot);
                float roll = DEEP + 0.42 * (n.g * 0.6 + n.b * 0.4) - 0.18 + 0.2 * (n2.g * 0.6 + n2.b * 0.4 - 0.5), knobs = n3.g * 0.55 + n3.b * 0.3 + n3.a * 0.15;
                if (foot < 0.4 * uCell) { vec4 n4 = cn(p + uEvo[2], 6.0, foot); knobs = mix(knobs, n4.g * 0.6 + n4.b * 0.4, 0.3 * smoothstep(0.4 * uCell, 0.1 * uCell, foot)); }
                over = hh - roll - 0.13 * (knobs - 0.5);
                if (over < 0.0) {
                    vec4 m = cn(p + uSunB * 9.0 * uCell + uEvo[1] + 190.0, 344.0, foot);
                    float muS = dot(pB / r, uSunB), face = clamp(1.0 + 2.6 * ((n.g * 0.6 + n.b * 0.4) - (m.g * 0.6 + m.b * 0.4)) + 0.7 * (n2.g - 0.5) + 1.1 * (knobs - 0.5), 0.35, 1.6);
                    vec3 S = deepTint(P.colour) * (sunDown(h, muS) * shade * max(muS * 0.8 + 0.2, 0.0) * 0.27 * face * exp(over * 2.6) + (skyLight(-uGasH, muS) * 0.45 + uRingShine * shade * 0.2) * (0.6 + 0.4 * face) * exp(over * 1.5));
                    float st = exp(-0.75 / uCell * smoothstep(0.0, -0.07, over) * dt), o = dot(T, vec3(0.3333)) * (1.0 - st);
                    L += T * S * (1.0 - st);
                    wsum += o;
                    tsum += o * t;
                    T *= st;
                    if (max(T.r, max(T.g, T.b)) < 0.02) {
                        L /= 1.0 - dot(T, vec3(0.3333));
                        T = vec3(0.0);
                        break;
                    }
                    t += dt * (0.8 + 0.4 * fract(jitter + float(i) * 0.618034));
                    continue;
                }
            }
            gBody = 0.0;
            float d = hh < BASE || hh > roofHere ? 0.0 : upperCloud(uPat + rdB * t, hh, P, foot, true);
            if (d < 0.004) {
                empty = true;
                if (gBody > 0.02) walk = 4; // (in a gap between billows)
                float free = max(dt * 2.6, min(4.0 * uCell, 0.15 * t + 0.5 * uCell)), stride = walk > 0 ? dt : free; // (clouds are at least so big)
                if (hh > roofHere) stride = sink < 0.0 ? max((hh - roofHere) * uU / max(-sink, 0.02) * 0.8, dt) : dt * 6.0;
                else if (over < 5.0) stride = max(min(free, over * uU / max(-sink, 0.15) * 0.7), dt);
                else if (hh < BASE) stride = sink > 0.0 ? max((BASE - hh) * uU / max(sink, 0.02) * 0.9, dt) : max(min((hh - DEEP - 0.5) * uU / max(-sink, 0.02), dt * 6.0), dt);
                stride = min(stride, max(P.away, walk > 0 ? dt : free)); // (not past a storm)
                if (lid) stride = dt;
                stride = min(stride, 5.0 * uU); // (the air is anything but even over longer stretches)
                walk = max(walk - 1, 0);
                float s1 = min(stride * (0.75 + 0.5 * fract(jitter + float(i) * 0.618034)), tOut - t + 0.01);
                gas(t, t + s1, mu, rdB, hh < -0.1 ? dimmed(coverAround(pB), hh) : 1.0);
                clear = s1;
                t += s1;
                continue;
            }
            const float DENSE = 1.6; // extinction of the densest cloud (1/km)
            float sigma = d * DENSE / uCell;
            dt *= 1.0 + 1.6 * (1.0 - T.g); // (what lies deeper inside matters less)
            if (empty && dt * sigma > 0.6) {
                // Just inside: back to where it begins.
                float lo = t - clear, hi = t;
                for (int k = 0; k < 7; k++) {
                    float m = 0.5 * (lo + hi), hm = heightAt(uH0, mu, m) / uU;
                    if (hm > BASE && upperCloud(uPat + rdB * m, hm, placeAt(uCamB + rdB * m), foot, true) > 0.02) hi = m;
                    else lo = m;
                }
                // (What one sees is a little way in: right at the edge its density would be a matter of luck.)
                t = hi + 0.3 * min(dt, 1.8 * uCell);
                h = heightAt(uH0, mu, t);
                hh = h / uU;
                pB = uCamB + rdB * t;
                P = placeAt(pB);
                sigma = max(upperCloud(uPat + rdB * t, hh, P, foot, true), 0.3) * DENSE / uCell;
            }
            empty = false;
            walk = 4;
            float crease = gCrease, up01 = gUp, muS = dot(pB / (uR + h), uSunB), od = 0.0, s0 = 0.0;
            gLids = false;
            for (int k = 0; k < 5 && muS > -0.1; k++) {
                float s1 = uU * (k == 0 ? 0.03 : k == 1 ? 0.09 : k == 2 ? 0.24 : k == 3 ? 0.6 : 1.4), sm = 0.5 * (s0 + s1);
                float hs = (h + sm * muS) / uU;
                if (hs > ROOF) break;
                Face Q = P;
                if (k > 2) Q = placeAt(pB + uSunB * sm);
                if (hs > BASE) od += upperCloud(uPat + rdB * t + uSunB * sm, hs, Q, max(foot, sm * 0.05), k < 3) * (s1 - s0) * DENSE / uCell;
                s0 = s1;
            }
            gLids = true;
            if (hh < 1.25 && muS > 0.04) {
                // (The lid of a storm is too thin for those steps: where does the light come through it?)
                float a = placeAt(pB + uSunB * ((1.4 - hh) * uU / muS)).anvil;
                od += smoothstep(0.3, 0.62, a * 0.75) * 0.35 * (0.05 + 0.12 * a) * 1.4 * uU / muS * DENSE / uCell;
            }
            vec3 lit = cloudLit(h, muS, od, clamp(0.25 + 0.9 * up01, 0.0, 1.0), topTint(P.colour, hh, P.tower + P.anvil), crease, ph0, ph1);
            vec3 glow = vec3(0.0);
            for (int f = 0; f < uFlashCount; f++) {
                float D = distance(uFlashes[f].xyz, rdB * t) / (27.0 * uCell);
                glow += vec3(0.72, 0.8, 1.0) * uFlashes[f].w * 2.0 / (1.0 + D * D * (1.0 + 0.6 * D));
            }
            float st = exp(-sigma * dt), o = dot(T, vec3(0.3333)) * (1.0 - st);
            L += T * lit * (1.0 - st);
            G += T * glow * (1.0 - st);
            wsum += o;
            tsum += o * t;
            T *= st;
            if (max(T.r, max(T.g, T.b)) < 0.02) {
                L /= 1.0 - dot(T, vec3(0.3333));
                T = vec3(0.0);
                break;
            }
            t += dt;
            clear = dt;
        }
    if (sheet) {
        vec3 pB = uCamB + rdB * top.x, up = normalize(pB);
        float muS = dot(up, uSunB), muV = abs(dot(up, rdB)), foot = top.x * uPxAngle;
        gPx = foot / uR / sqrt(max(muV, 0.08));
        gSun = sunLeft(pB);
        Face F = giantFace(up);
        // (Its hills lean to the sun or away from it.)
        vec3 to = uSunB - up * muS;
        float across = max(length(to), 1e-3), step_ = max(foot * 3.0, 6.0 * uCell);
        Face F2 = giantFace(normalize(pB + to / across * step_));
        float slope = (faceHeight(F2) - faceHeight(F)) * uU / step_ * across;
        L += T * faceLight(F, sunDown(0.0, muS) * max(muS, 0.0) / PI, skyLight(0.0, muS) * 0.9 + uRingShine / PI, clamp(slope / max(muS, 0.15) * FACE_RELIEF, -0.5, 0.65)) * mix(0.72, 1.0, pow(muV, 0.35));
        for (int f = 0; f < uFlashCount; f++) {
            float D = distance(uFlashes[f].xyz, rdB * top.x) / (27.0 * uCell);
            G += T * vec3(0.72, 0.8, 1.0) * uFlashes[f].w * 2.0 / (1.0 + D * D * (1.0 + 0.6 * D));
        }
        wsum += 1.0;
        tsum += top.x;
        T = vec3(0.0);
    } else if (max(T.r, T.b) > 0.0 && t < tEnd) {
        vec2 floor_ = crossing(uH0, mu, DEEP * uU);
        if (!under && floor_.x > t && floor_.x < 1e8) {
            // (Its steps ran out above the lower deck.)
            vec3 pB = uCamB + rdB * floor_.x;
            Face P = placeAt(pB);
            float muS = dot(normalize(pB), uSunB), h = DEEP * uU, shade = dimmed(P.cover, DEEP);
            gas(t, floor_.x, mu, rdB, dimmed(coverAround(pB), DEEP));
            gSun = sunLeft(pB);
            L += T * deepTint(P.colour) * (sunDown(h, muS) * shade * max(muS * 0.8 + 0.2, 0.0) * 0.27 + skyLight(-uGasH, muS) * 0.45 + uRingShine * shade * 0.2);
            T = vec3(0.0);
            t = tEnd;
        }
        // Out through the top.
        if (tEnd > air.y - 1.0 && high.y > 0.0 && T.g > 0.0) aurora(high.y, rdB, abs(dot(normalize(uCamB + rdB * high.y), rdB)));
        for (int i = 0; i < 4; i++) {
            float a = float(i) / 4.0, b = float(i + 1) / 4.0;
            gas(mix(t, tEnd, a * a), mix(t, tEnd, b * b), mu, rdB, 1.0);
        }
    }
    outCloud = vec4(max(L, vec3(0.0)), dot(T, vec3(0.3333)));
    if (wsum > 1e-3) outDist = tsum / wsum * (uFast ? -1000.0 : 1000.0); // (see planet/cloud_resolve.frag)
    outGlow = vec4(min(G, vec3(1e3)), 1.0 - outCloud.a);
}
