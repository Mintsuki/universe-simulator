// The middle and high clouds close by: volumes on the pattern of the sheets that stand for them
// from afar (high_clouds.glsl), column by column as opaque as those. Altostratus lies in soft
// swells some hundred metres deep, altocumulus in lumps with domed tops, lenses thin out to
// their rims, and ice hangs in fibres. Included by clouds_volume.frag.
#define uHighDrift uCloudOffset
uniform sampler3D uNoise3D;
#include "planet/high_clouds.glsl"

const vec2 HIGH_DEEP = vec2(1000.0, 650.0); // how far they reach up and down at most (m)
uniform sampler2DArray uHighMap;            // see high_grid.comp
uniform vec3 uHighN, uHighE1, uHighE2;
uniform float uHighHalf;
uniform vec2 uHighShift;

// Light and transmittance of layer k along the ray from one distance to another, and how far it is.
vec4 marchHigh(int k, vec3 ro, vec3 rd, float tFrom, float tStop, mat3 toBody, float jitter, float ph0, float ph1, float ph2, out float dist) {
    dist = 1e30;
    float R = uHighR[k], deep = HIGH_DEEP[k], r0 = length(ro);
    vec2 hi = sphereHit(ro, rd, R + deep), lo = sphereHit(ro, rd, R - deep);
    if (hi.y <= 0.0 || hi.x > 1e29) return vec4(0.0, 0.0, 0.0, 1.0);
    bool down = lo.x > 0.0 && lo.x < 1e29;
    float a = r0 > R + deep ? hi.x : r0 > R - deep ? 0.0 : max(lo.y, 0.0), b = min(min(r0 > R - deep && down ? lo.x : hi.y, tStop), HIGH_FAR);
    a = max(a, tFrom);
    if (b <= a) return vec4(0.0, 0.0, 0.0, 1.0);
    vec3 sunB = toBody * uSunDir, L = vec3(0.0), along = vec3(0.0);
    float T = 1.0, ws = 0.0, ts = 0.0, cosT = dot(rd, uSunDir), wS = 0.0;
    HighLayer H = HighLayer(0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, vec3(0.0));
    float t = a;
    float clear = 1.0; // longer steps where there is nothing (looked at anywhere within: a stretch left out would be so for all pixels alike, and show as stripes)
    for (int i = 0; i < 150 && t < b; i++) {
        float dt = min((26.0 + 0.015 * t) * clear, b - t + 1.0), at = t + dt * fract(jitter + float(i) * 0.618034);
        vec3 pb = toBody * (ro + rd * at);
        float r = length(pb), h = r - R, foot = max(at * uPxAngle * 1.3, dt * 0.1);
        vec3 up = pb / r, place = up * R;
        t += dt;
        // Falling ice trails behind: the lower, the farther along its streak.
        if (k == 1) place += along * h * 2.2 * wS;
        vec2 q = (vec2(dot(place, uHighE1), dot(place, uHighE2)) * (R / max(dot(place, uHighN), 1.0)) + uHighShift) / uHighHalf;
        clear = 2.0;
        if (max(abs(q.x), abs(q.y)) > 0.995) continue;
        vec4 A = textureLod(uHighMap, vec3(q * 0.5 + 0.5, float(k * 2)), 0.0);
        if (A.r < 0.004) continue;
        vec4 C = textureLod(uHighMap, vec3(q * 0.5 + 0.5, float(k * 2 + 1)), 0.0);
        H.alpha = A.r;
        H.tufts = A.g;
        float tau = -log(1.0 - min(A.r, 0.97)), mid = C.r, slope = 0.0, heaped = 0.0, half_;
        if (k == 0) {
            H.lens = max(-A.a, 0.0);
            H.fill = max(A.a, 0.0);
            heaped = smoothstep(0.25, 0.7, A.b);
            slope = C.g;
            half_ = mix(180.0, 560.0, H.alpha);
            float lens = smoothstep(0.0, 0.15, H.lens);
            half_ = mix(half_, 40.0 + 380.0 * H.lens, lens);
            mid *= 1.0 - lens;
            heaped *= 1.0 - lens;
        } else {
            H.fill = A.b;
            wS = A.a;
            along = uHighE1 * C.g + uHighE2 * C.b;
            half_ = mix(440.0, 20.0 + 80.0 * sqrt(H.tufts), clamp(H.fill * 2.0, 0.0, 1.0)); // (tiny heaps are flat ones)
            tau *= 0.75;
        }
        clear = 1.0;
        if (abs(h - mid * (1.0 - heaped)) > max(1.45 * half_, heaped * 620.0)) continue;
        // Lumps and rags, the closer the finer.
        vec3 pq = pb + uHighDrift + uEvo[3];
        float lod = max(log2(foot / 13.4), 0.0), sigma = 0.0, over = 0.5, od;
        vec4 n = textureLod(uCloudNoise, pq / 1720.0, lod);
        if (k == 1) n = (n + textureLod(uCloudNoise, (pq + along * 380.0) / 1720.0, lod) + textureLod(uCloudNoise, (pq - along * 380.0) / 1720.0, lod)) / 3.0; // (combed out)
        float e = n.g * 0.5 + n.b * 0.3 + n.a * 0.2;
        float mu = dot(up, sunB), face = 0.0;
        if (heaped < 1.0) { // a sheet: the thickness of the clouds over a place, spread over its depth
            float u = (h - mid) / half_, v = clamp(u, -1.0, 1.0);
            sigma = tau * clamp(1.0 - u * u + (e - 0.5) * (k == 0 ? mix(1.0, 0.15, smoothstep(0.02, 0.2, H.lens)) : 2.4), 0.0, 1.5) / (1.3333 * half_);
            over = (0.6667 - v + v * v * v / 3.0) * 0.75;
        }
        od = tau * over;
        // (Lit where the next lump towards the sun is lower.)
        vec4 m = k == 0 ? textureLod(uCloudNoise, (pq + sunB * 110.0) / 1720.0, lod) : n;
        float eS = m.g * 0.5 + m.b * 0.3 + m.a * 0.2;
        face = slope * 2.6 + (e - eS) * mix(0.8, 0.1, smoothstep(0.02, 0.2, H.lens));
        vec3 heapLit = vec3(0.0);
        if (heaped > 0.0) { // heaps: flat below, domed above, with billows and rags like the great ones
            float big = sqrt(clamp(H.tufts * 1.7, 0.0, 1.0)), deepUp = 40.0 + 420.0 * big, deepDown = 20.0 + 90.0 * big;
            float u = h > 0.0 ? h / deepUp : -h / deepDown, d = 0.0, crease = 0.5;
            float body = big * (1.0 - u * u);
            if (body > 0.05) {
                gFoot = foot;
                d = carve(body, pq * 1.6, 1.0, 0.13 + 0.5 * max(h, 0.0) / deepUp, 0.45, 1.0);
                crease = gCrease;
            }
            float film = H.fill * H.fill * 0.22 * exp(-abs(h) / 90.0) / 180.0, dens = max(d * 0.03 * big, film);
            sigma = mix(sigma, dens, heaped);
            if (dens > 0.0) {
                // Towards the sun: what of this heap lies on the way.
                float odS = 0.0;
                for (int j = 0; j < 2 && d > 0.0 && T > 0.25; j++) {
                    float s1 = j == 0 ? 45.0 : 140.0, ds = j == 0 ? 70.0 : 130.0;
                    float hs = h + mu * s1, us = hs > 0.0 ? hs / deepUp : -hs / deepDown;
                    float bs = big * (1.0 - us * us);
                    if (bs > 0.05) odS += carve(bs, (pq + sunB * s1) * 1.6, 1.0, 0.13 + 0.5 * max(hs, 0.0) / deepUp, 0.45, 1.0) * 0.03 * big * ds;
                }
                float above = max(1.0 - max(h, 0.0) / deepUp, 0.0) * big * d;
                heapLit = cloudLight(ro + rd * at, pb, r, (ro + rd * at) / r, odS + above * 1.2, above * 4.0, dens, clamp((h + deepDown) / (deepUp + deepDown), 0.0, 1.0), crease, 0.0, cosT, ph0, ph1, ph2) / max(vec3(uCloudColor), vec3(1e-3));
            }
        }
        if (sigma <= 0.0) continue;
        sigma *= highVolume(k, at);
        od /= clamp(mu, 0.16, 1.0);
        vec3 Tsun = uHasAtm == 1 ? transmittanceToTop(r, mu) : vec3(1.0);
        float shade = k == 0 ? 0.34 + 0.72 * exp(-0.32 * od) : 0.6 + 0.45 * exp(-0.32 * od);
        // Slopes that face the sun, and hollows between the lumps.
        shade *= clamp(1.0 + face * mix(1.6, 0.6, clamp(mu, 0.0, 1.0)), 0.55, 1.35) * (0.86 + 0.28 * e);
        vec3 S = Tsun * smoothstep(-0.1, 0.06, mu) * (highForward(k, cosT, H.alpha) * shade * max(mu * 0.6 + 0.4, 0.0) / PI) + skyAmbient(r, mu) * 0.8 * (1.05 - 0.4 * min(od * 0.3, 1.0));
        S = mix(S, heapLit, heaped);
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
