// The main clouds between those close by (cloud_field.glsl) and those so far off that their height is no more than a
// pixel or two (cloud_far.glsl): volumes as well, made of the pattern of the sheet that takes over from them.
// A ray goes down through the layer in steps, finds where the cloud begins, and looks from there towards the sun for other
// clouds, and for more of the same. For clouds_volume.frag.
#include "planet/cloud_far.glsl"

// The weather at a direction, foot metres to the pixel.
vec4 deepWeather(vec3 up, float t, float foot) {
    float lod = max(log2(t * uPxAngle / uWeatherTexelM), 0.0);
    vec4 W = textureLod(uWeather, up, lod);
    if (uWeatherMix > 0.0) W = mix(W, textureLod(uWeatherNext, up, lod), uWeatherMix);
    cloudBanks(up * uCloudR, gWind, foot, W);
    return W;
}

struct Deep {
    float cov, type;    // see farKind()
    float vig;          // how lively its heaps are
    float base, top;    // radius of the undersides; how high the clouds reach above that (m)
    float rain;
    float folds;        // see deckFolds()
};
Deep deepAt(vec3 up, float t, float foot) {
    vec4 W = deepWeather(up, t, foot);
    vec2 k = farKind(W);
    Deep D = Deep(k.x, k.y, 1.0, cloudBase(up), cloudTop(k.y) * uCloudThick, W.b, 0.0);
    float heapy = smoothstep(0.2, 0.36, k.y);
    if (k.x > 0.03) D.folds = deckFolds(up * uCloudR + gWind, foot), D.top *= 1.0 + 0.5 * clamp(D.folds, -0.7, 0.7) * (1.0 - 0.5 * heapy);
    if (heapy > 0.0 && k.x > 0.03) {
        vec4 nv = patterned(up * uCloudR + gWind + gWarp + uEvo[2], 43000.0, vec3(0.43), max(log2(foot / 336.0), 0.0));
        D.vig = mix(1.0, smoothstep(0.25, 0.72, nv.b * 0.55 + nv.a * 0.45), heapy);
        D.top *= mix(1.0, 0.65 + 0.6 * D.vig, heapy);
    }
    return D;
}

// How much of a pixel is cloud at a place, 0..1; u: how high in it; lost: how much of the pattern is too small to be seen;
// thick: how far above its limit the pattern is there, a measure of how thick the cloud is.
float deepBody(vec3 pb, float r, Deep D, float foot, out float u, out float lost, out float thick) {
    float alt = r - D.base;
    u = alt / D.top;
    lost = thick = 0.0;
    if (u <= 0.0 || u >= 1.45 || D.cov < 0.03) return 0.0;
    vec3 up = pb / r;
    float heapy = smoothstep(0.2, 0.36, D.type), sheet = 1.0 - heapy, sc = smoothstep(0.06, 0.14, D.type) * (1.0 - smoothstep(0.3, 0.42, D.type));
    vec2 f = farShape(pb + gWind + gWarp + up * alt * 1.3, D.type, foot);
    float s = f.x, blur = f.y;
    lost = min(blur * 4.6, 1.0);
    // (As in farClouds(): the higher of two places is higher than either.)
    s += 0.5 * blur * clamp(D.top * 5.4e-4 * (1.0 + sc), 0.0, 1.0);
    float c = D.cov * mix(1.0, 0.74 + 0.34 * D.vig, heapy);
    float span = max(c, 0.4 * sheet), edge = mix(mix(0.589, 0.226, D.vig), 0.347, sheet);
    float soft = sqrt(0.0104 * span * span + blur * blur + 0.0144 * D.cov * D.cov * heapy * lost * lost) * (1.0 + 0.8 * (1.0 - cloudKept(foot, D.type)));
    thick = s - (1.0 - c + (edge + 0.05) * span);
    if (foot < 700.0 && thick > -0.25) {
        // Billows, as long as they can be seen: rounded knobs with creases between them (see carve()).
        vec4 n = textureLod(uCloudNoise, (pb + gWind + up * alt * mix(1.3, 0.25, heapy) + uEvo[3]) / 4000.0, max(log2(foot / 31.0), 0.0));
        thick += (n.g * 0.55 + n.b * 0.3 + n.a * 0.15 - 0.49) * mix(0.5, 0.9, heapy) * (1.0 - smoothstep(250.0, 700.0, foot));
    }
    // Where the pattern is stronger the cloud is higher: its top is a country of hills and valleys, not a table.
    float dome = mix(0.62, 0.5, heapy) * pow(max(u - mix(0.25, 0.1, heapy), 0.0), mix(1.0, 1.3, heapy));
    return smoothstep(-1.0, 1.0, (thick - dome * mix(1.0, 0.45, lost)) / (soft * mix(1.5, 1.9, lost))) * smoothstep(0.0, 0.05, u);
}

// How brightly the clouds shine at a place, as seen from above (see cloudShine()); 1 where they are close, or seen from below.
Deep gShineD;
vec3 gShineAt = vec3(0.0);
float shineHere(vec3 pb, float t, float down) {
    float w = smoothstep(4000.0, 40000.0, t) * smoothstep(-0.03, 0.06, down);
    if (w <= 0.0) return 1.0;
    vec3 up = normalize(pb);
    float foot = max(t * uPxAngle, 60.0), u, lost, thick;
    if (distance(pb, gShineAt) > 1500.0) gShineD = deepAt(up, t, foot), gShineAt = pb;
    if (gShineD.cov < 0.03) return 1.0;
    deepBody(up * (gShineD.base + 0.3 * gShineD.top), gShineD.base + 0.3 * gShineD.top, gShineD, foot, u, lost, thick);
    return mix(1.0, cloudShine(thick, gShineD.top, gShineD.vig, smoothstep(0.2, 0.36, gShineD.type), lost, gShineD.folds), w);
}

// What the clouds beyond the maps of their shadows (shadows.glsl) leave of the light on the ground, t along the ray.
uniform int uCloudShadowOn;
uniform vec3 uCsN[2], uCsE1[2], uCsE2[2];
uniform vec2 uCsExtent;
float shadeOnGround(vec3 pb, vec3 sunB, float t) {
    float r = length(pb), px = t * uPxAngle, w = 1.0 - smoothstep(1500.0, 3000.0, px);
    vec3 up = pb / r;
    float mu = dot(up, sunB);
    w *= smoothstep(-0.02, 0.06, mu);
    if (w <= 0.0) return 1.0;
    float base = cloudBase(up);
    vec3 at = pb + sunB * (max(base - r, 0.0) / max(mu, 0.08)), d = normalize(at);
    if (uCloudShadowOn == 1 && dot(d, uCsN[1]) > 0.5) {
        vec2 q = vec2(dot(d, uCsE1[1]), dot(d, uCsE2[1])) / dot(d, uCsN[1]) * uCloudR / uCsExtent.y;
        w *= smoothstep(0.8, 0.98, max(abs(q.x), abs(q.y)));
        if (w <= 0.0) return 1.0;
    }
    float lod = max(log2(px / uWeatherTexelM), 0.0);
    vec4 W = textureLod(uWeather, d, lod);
    if (uWeatherMix > 0.0) W = mix(W, textureLod(uWeatherNext, d, lod), uWeatherMix);
    gRough = true;
    // (The light of the sky stays.)
    return 1.0 - 0.74 * w * farClouds(at, sunB, base, W, max(px, 150.0));
}

// Light and transmittance along the ray between t0 and t1, and at what distance.
vec4 marchDeep(vec3 ro, vec3 rd, float t0, float t1, float down, mat3 toBody, vec3 sunB, float jitter, float cosT, float ph0, float ph1, float ph2, out float dist) {
    dist = 1e30;
    vec3 L = vec3(0.0), lit = vec3(0.0);
    float T = 1.0, ws = 0.0, ts = 0.0, t = t0, wAt = -1e9, before = 0.0, unlit = 1.0;
    Deep D = Deep(0.0, 0.0, 1.0, uCloudR, 1000.0, 0.0, 0.0);
    int lights = 0;
    float shine = 1.0;
    bool first = true;
    int most = down > 0.02 ? 44 : 26; // (level looks from close by end in haze)
    for (int i = 0; i < most && t < t1; i++) {
        vec3 p = ro + rd * t;
        float r = length(p), climb = dot(p, rd) / r, steep = max(abs(climb), 0.02), late = 1.0 + 0.08 * max(float(i) - (down > 0.02 ? 26.0 : 10.0), 0.0);
        vec3 pb = toBody * p, up = pb / r;
        float px = t * uPxAngle, foot = px / sqrt(max(steep, 0.1));
        // (The weather changes over some kilometres; the way down through the clouds is mostly shorter.)
        if (abs(t - wAt) * sqrt(max(1.0 - climb * climb, 0.0)) > max(2500.0, 3.0 * foot)) D = deepAt(up, t, foot), wAt = t;
        float dt = clamp(0.085 * D.top / steep, 0.6 * px, 700.0 + 0.012 * t) * late, over = r - D.base - 1.45 * D.top;
        if (first) t += dt * (0.3 + 0.4 * jitter), first = false; // (much more would leave the clouds grainy)
        if (D.cov < 0.03 || over > 0.0 || r < D.base) {
            // Above the clouds, below them, or where there are none.
            float go = over > 0.0 && climb < 0.0 ? over / steep : r < D.base && climb > 0.0 ? (D.base - r) / steep : 0.0;
            t += max(D.cov < 0.03 ? max(2500.0, 3.0 * foot) : min(go, 8.0 * dt + 4000.0), dt);
            before = 0.0;
            continue;
        }
        float u, lost, thick, f = deepBody(pb, r, D, foot, u, lost, thick) * (1.0 - cloudVolume(t, down)) * (1.0 - cloudSheet(px));
        if (f < 0.004) {
            before = dt;
            t += dt;
            continue;
        }
        if (before > 0.0 && f > 0.3) {
            // Just inside: back to where it begins.
            float lo = t - before, hi = t;
            for (int k = 0; k < 3; k++) {
                float m = 0.5 * (lo + hi), a, b, c;
                vec3 q = toBody * (ro + rd * m);
                if (deepBody(q, length(q), D, foot, a, b, c) > 0.25) hi = m;
                else lo = m;
            }
            t = hi;
            p = ro + rd * t;
            r = length(p);
            pb = toBody * p;
            up = pb / r;
            f = max(deepBody(pb, r, D, foot, u, lost, thick) * (1.0 - cloudVolume(t, down)) * (1.0 - cloudSheet(px)), 0.02);
        }
        before = 0.0;
        // What can be told apart is solid soon; the rest hides just as much of what is below as there is of it.
        float solid = -log(1.0 - min(f, 0.995)) * mix(5.0, 1.2, lost) / D.top;
        if (unlit > 0.12 && lights < 4) {
            unlit = 0.0;
            lights++;
            float water = mix(0.022, 0.03, smoothstep(0.2, 0.36, D.type)), od = 0.0, s0 = 0.0, a, b, c;
            // Towards the sun: the rest of this cloud, then its neighbours.
            for (int k = 0; k < 4; k++) {
                float s1 = D.top * (k == 0 ? 0.07 : k == 1 ? 0.25 : k == 2 ? 0.7 : 1.7), sm = 0.5 * (s0 + s1);
                vec3 q = pb + sunB * sm;
                float x = deepBody(q, length(q), D, max(foot, sm * 0.25), a, b, c);
                od += x * x * (s1 - s0) * water;
                s0 = s1;
            }
            od = mix(od, min(od, 5.0), lost);
            float over_ = 4.5 + max(1.0 - u, 0.0) * f * D.top * water * 0.6;
            lit = cloudLight(p, pb, r, p / r, od, over_, 0.03, clamp(u, 0.0, 1.0), 0.5, smoothstep(0.2, 0.8, D.rain), cosT, ph0, ph1, ph2);
            // (1.2: fitted to the clouds close by.)
            shine = down > -0.03 ? cloudShine(thick, D.top, D.vig, smoothstep(0.2, 0.36, D.type), lost, D.folds) : 1.0;
            lit *= 1.2 * shineLight(shine);
        }
        float st = exp(-solid * shineOpaque(shine) * dt);
        L += T * lit * (1.0 - st);
        ws += T * (1.0 - st);
        ts += T * (1.0 - st) * t;
        unlit += T * (1.0 - st);
        T *= st;
        if (T < 0.02) break;
        t += dt;
    }
    if (ws > 1e-4) dist = ts / ws;
    if (T < 0.02) L /= max(1.0 - T, 1e-3), T = 0.0;
    return vec4(L, T);
}
