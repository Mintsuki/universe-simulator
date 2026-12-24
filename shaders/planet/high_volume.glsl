// The middle and high clouds close by: volumes on the pattern of the sheets that stand for them
// from afar (high_clouds.glsl), column by column as opaque as those. Altostratus lies in soft
// swells some hundred metres deep, altocumulus in lumps with domed tops, lenses thin out to
// their rims, and ice hangs in fibres. Included by clouds_volume.frag.
#define uHighDrift uCloudOffset
uniform sampler3D uNoise3D;
#include "planet/high_clouds.glsl"

const vec2 HIGH_DEEP = vec2(1000.0, 650.0); // how far they reach up and down at most (m)

// Light and transmittance of layer k along the ray, and its distance.
vec4 marchHigh(int k, vec3 ro, vec3 rd, float tStop, mat3 toBody, float jitter, out float dist) {
    dist = 1e30;
    float R = uHighR[k], deep = HIGH_DEEP[k], r0 = length(ro);
    vec2 hi = sphereHit(ro, rd, R + deep), lo = sphereHit(ro, rd, R - deep);
    if (hi.y <= 0.0 || hi.x > 1e29) return vec4(0.0, 0.0, 0.0, 1.0);
    bool down = lo.x > 0.0 && lo.x < 1e29;
    float a = r0 > R + deep ? hi.x : r0 > R - deep ? 0.0 : max(lo.y, 0.0), b = min(min(r0 > R - deep && down ? lo.x : hi.y, tStop), 34000.0);
    if (b <= a) return vec4(0.0, 0.0, 0.0, 1.0);
    vec3 sunB = toBody * uSunDir, rdB = toBody * rd, L = vec3(0.0);
    float T = 1.0, ws = 0.0, ts = 0.0, cosT = dot(rd, uSunDir);
    HighLayer H;
    vec3 seen = vec3(0.0), side = sunB; // the place H was worked out for; towards the sun, level
    float t = a, heaped = 0.0, tau = 0.0, half_ = 1.0, mid = 0.0, slope = 0.0;
    float clear = 1.0; // longer steps where there is nothing (looked at anywhere within: a stretch left out would be so for all pixels alike, and show as stripes)
    for (int i = 0; i < 60 && t < b; i++) {
        float dt = min((50.0 + 0.05 * t) * clear, b - t + 1.0), at = t + dt * fract(jitter + float(i) * 0.618034);
        vec3 pb = toBody * (ro + rd * at);
        float r = length(pb), h = r - R, foot = max(at * uPxAngle * 1.3, dt * 0.1);
        vec3 up = pb / r, place = up * R;
        t += dt;
        // Falling ice trails behind: the lower, the farther along its streak.
        if (k == 1 && seen != vec3(0.0)) place += H.along * h * 2.2 * H.wS;
        // (Going steeply through a layer one stays over the same place.)
        if (length(place - seen) > 20.0 + 0.004 * at) {
            seen = place;
            H = highLayer(k, place, at, foot, 1);
            tau = -log(1.0 - min(H.alpha, 0.97));
            vec3 p = place + uHighDrift;
            if (k == 0) {
                heaped = smoothstep(0.25, 0.7, H.kind);
                side = sunB - up * dot(sunB, up);
                side /= max(length(side), 1e-3);
                // Swells, and how they face the sun.
                float swell = hcNoise(p, 43000.0, foot) + 0.4 * hcNoiseG(p, 17200.0, foot);
                slope = (swell - hcNoise(p + side * 500.0, 43000.0, foot) - 0.4 * hcNoiseG(p + side * 500.0, 17200.0, foot)) * 1.7;
                mid = (swell - 0.7) * 850.0;
                half_ = mix(180.0, 560.0, H.alpha);
                float lens = smoothstep(0.0, 0.15, H.lens);
                half_ = mix(half_, 40.0 + 380.0 * H.lens, lens);
                mid *= 1.0 - lens;
                heaped *= 1.0 - lens;
            } else {
                mid = (hcNoiseG(p, 43000.0, foot) - 0.5) * 600.0 * (1.0 - clamp(H.fill, 0.0, 1.0));
                half_ = mix(440.0, 20.0 + 80.0 * sqrt(H.tufts), clamp(H.fill * 2.0, 0.0, 1.0)); // (tiny heaps are flat ones)
                tau *= 0.75;
            }
        }
        clear = tau < 0.004 ? 1.8 : 1.0;
        if (tau < 0.004) continue;
        if (abs(h - mid * (1.0 - heaped)) > max(1.45 * half_, heaped * 620.0)) continue;
        // Lumps and rags, the closer the finer.
        vec3 q = pb + uHighDrift + uEvo[3];
        float lod = max(log2(foot / 13.4), 0.0), sigma = 0.0, over = 0.5, od;
        vec4 n = textureLod(uCloudNoise, q / 1720.0, lod);
        if (k == 1) n = (n + textureLod(uCloudNoise, (q + H.along * 380.0) / 1720.0, lod) + textureLod(uCloudNoise, (q - H.along * 380.0) / 1720.0, lod)) / 3.0; // (combed out)
        float e = n.g * 0.5 + n.b * 0.3 + n.a * 0.2;
        float mu = dot(up, sunB), face = 0.0;
        if (heaped < 1.0) { // a sheet: the thickness of the clouds over a place, spread over its depth
            float u = (h - mid) / half_, v = clamp(u, -1.0, 1.0);
            sigma = tau * clamp(1.0 - u * u + (e - 0.5) * (k == 0 ? mix(1.0, 0.15, smoothstep(0.02, 0.2, H.lens)) : 2.4), 0.0, 1.5) / (1.3333 * half_);
            over = (0.6667 - v + v * v * v / 3.0) * 0.75;
        }
        od = tau * over;
        // (Lit where the next lump towards the sun is lower.)
        vec4 m = k == 0 ? textureLod(uCloudNoise, (q + sunB * 110.0) / 1720.0, lod) : n;
        float eS = m.g * 0.5 + m.b * 0.3 + m.a * 0.2;
        face = slope * 2.6 + (e - eS) * mix(0.8, 0.1, smoothstep(0.02, 0.2, H.lens));
        if (heaped > 0.0) { // heaps: domed above, flatter below, and knobbly
            float big = sqrt(clamp(H.tufts * 1.7, 0.0, 1.0)), u = h > 0.0 ? h / (30.0 + 430.0 * big) : h / (20.0 + 190.0 * big);
            float g = big * 1.15 - u * u * big - (1.0 - e) * 0.75, d = smoothstep(0.0, 0.3, g) * smoothstep(0.02, 0.2, big);
            sigma = mix(sigma, max(d * 0.02, H.fill * H.fill * 0.22 * exp(-abs(h) / 90.0) / 180.0), heaped);
            od = mix(od, max(big * (0.75 - 0.6 * u), 0.0) * 5.0 * d, heaped);
            face = mix(face, (e - eS) * 1.6, heaped);
        }
        if (sigma <= 0.0) continue;
        sigma *= highVolume(k, at);
        od /= clamp(mu, 0.16, 1.0);
        vec3 Tsun = uHasAtm == 1 ? transmittanceToTop(r, mu) : vec3(1.0);
        float shade = k == 0 ? 0.34 + 0.72 * exp(-0.32 * od) : 0.6 + 0.45 * exp(-0.32 * od);
        // Slopes that face the sun, and hollows between the lumps.
        shade *= clamp(1.0 + face * mix(1.6, 0.6, clamp(mu, 0.0, 1.0)), 0.55, 1.35) * (0.86 + 0.28 * e);
        vec3 S = Tsun * smoothstep(-0.1, 0.06, mu) * (highForward(k, cosT, H.alpha) * shade * max(mu * 0.6 + 0.4, 0.0) / PI) + skyAmbient(r, mu) * 0.8 * (1.05 - 0.4 * min(od * 0.3, 1.0));
        float st = exp(-sigma * dt);
        L += T * S * uCloudColor * (1.0 - st);
        ws += T * (1.0 - st);
        ts += T * (1.0 - st) * at;
        T *= st;
        if (T < 0.02) break;
    }
    if (ws > 1e-3) dist = ts / ws;
    return vec4(L, T);
}
