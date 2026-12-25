// Puts the clouds together at full resolution. Each frame the march
// (clouds_volume.frag) sees one pixel of every 2x2, 3x3 or 4x4 block, a different one each
// time; the rest come from the picture of the frames before, moved along with
// camera, planet and wind.
//   uRawCol: light, transmittance; uRawDist: distance (m, 1e30 none, negative for what turns fast)
//   out: the same light and transmittance; and in km the distance (60000 none), how
//   far the scene behind it was, and how many looks went into it.
#include "common/common.glsl"

in vec2 vUV;
layout(location = 0) out vec4 outCol;
layout(location = 1) out vec4 outInfo;

uniform sampler2D uDepth;
uniform sampler2D uRawCol, uRawDist;
uniform sampler2D uPrevCol, uPrevInfo;
uniform ivec2 uSub;           // the pixel of each block seen this frame
uniform int uBlock;           // side of the blocks
uniform int uHistory;         // the previous picture is valid
uniform int uNoScene;         // 1: nothing stands before or in them (the sky of a giant)
uniform mat4 uPrevViewProj;   // previous frame (rotation-only view, camera at origin)
uniform mat3 uToPrev;         // from a place relative to the camera now to the same bit of
uniform vec3 uPrevShift;      // cloud relative to the camera then: turn, then move (m)

const float NONE = 60000.0;

float sceneAt(ivec2 p, out vec3 rd) {
    rd = rayDirFromNdc((vec2(p) + 0.5) / uViewport.xy * 2.0 - 1.0);
    float d = uNoScene == 1 ? 0.0 : texelFetch(uDepth, p, 0).r;
    vec3 fwd = -vec3(uView[0][2], uView[1][2], uView[2][2]);
    return d > 0.0 ? viewZFromDepth(d) / max(dot(rd, fwd), 1e-4) : 1e30;
}

// The previous picture between its pixels, without the blur of plain bilinear
// (Catmull-Rom in five fetches).
vec4 sharpFetch(vec2 uv) {
    vec2 size = uViewport.xy, p = uv * size, c = floor(p - 0.5) + 0.5, f = p - c;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2, t0 = (c - 1.0) / size, t3 = (c + 2.0) / size, t12 = (c + w2 / w12) / size;
    vec4 s = textureLod(uPrevCol, vec2(t12.x, t0.y), 0.0) * (w12.x * w0.y) + textureLod(uPrevCol, vec2(t0.x, t12.y), 0.0) * (w0.x * w12.y) +
             textureLod(uPrevCol, t12, 0.0) * (w12.x * w12.y) + textureLod(uPrevCol, vec2(t3.x, t12.y), 0.0) * (w3.x * w12.y) +
             textureLod(uPrevCol, vec2(t12.x, t3.y), 0.0) * (w12.x * w3.y);
    float w = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return s / w;
}

// c held within the limits around mid: drawn towards it as a whole. (Were every colour held by itself, or
// put right at a pace of its own, the edges of all that changes would shine yellow and purple.)
vec4 within(vec4 c, vec4 mid, vec4 limit) {
    vec3 off = abs(c.rgb - mid.rgb) / max(limit.rgb, vec3(1e-6));
    return vec4(mid.rgb + (c.rgb - mid.rgb) / max(max(off.r, max(off.g, off.b)), 1.0), clamp(c.a, mid.a - limit.a, mid.a + limit.a));
}

void main() {
    ivec2 px = ivec2(gl_FragCoord.xy), rawMax = (ivec2(uViewport.xy) + uBlock - 1) / uBlock - 1, pxMax = ivec2(uViewport.xy) - 1;
    vec3 rd;
    float tScene = sceneAt(px, rd), zHere = uNoScene == 1 ? 0.0 : texelFetch(uDepth, px, 0).r;
    float limit = tScene * 1.02 + 2.0;

    // What this frame saw around here: only looks that ended on the same surface count.
    ivec2 h0 = ivec2(floor(vec2(px - uSub) / float(uBlock) + 0.5));
    vec4 sum = vec4(0.0), sum2 = vec4(0.0), blend = vec4(0.0), mine = vec4(0.0, 0.0, 0.0, 1.0);
    float n = 0.0, wb = 0.0, dSum = 0.0, dW = 0.0, mineD = 1e30, turning = 0.0;
    vec4 spare = vec4(0.0); // clouds well in front of whatever stands behind them: light, distance times opacity
    float spareT = 0.0, spareW = 0.0;
    vec4 wide = vec4(0.0);  // a softer mean, for where there is no past to go by
    float wideW = 0.0;
    bool fresh = false;
    vec4 lookC[5]; // the looks that count: what and where
    ivec2 lookAt[5];
    int m = 0;
    for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++) {
            if (i * j != 0) continue; // (the nearest and its four neighbours)
            ivec2 h = clamp(h0 + ivec2(i, j), ivec2(0), rawMax);
            ivec2 at = min(h * uBlock + uSub, pxMax);
            vec4 c = texelFetch(uRawCol, h, 0);
            float d = texelFetch(uRawDist, h, 0).r;
            if (d < 0.0) { d = -d; turning = 1.0; }
            if (at == px) { fresh = true; mine = c; mineD = d; }
            float z = uNoScene == 1 ? 0.0 : texelFetch(uDepth, at, 0).r; // (reversed: near over distance)
            vec2 off = vec2(at - px);
            float w = exp(-dot(off, off) * 2.2 / float(uBlock * uBlock));
            if (d < 0.9 * tScene) {
                spare += vec4(c.rgb, d * (1.0 - c.a)) * w;
                spareT += c.a * w;
                spareW += w;
            }
            if ((zHere > 0.0) != (z > 0.0) || (zHere > 0.0 && abs(z - zHere) > 0.12 * max(z, zHere) + 3.0 / uCamInfo.x * z * zHere)) continue;
            if (d < 1e29 && d > limit) continue;
            sum += c;
            sum2 += c * c;
            n += 1.0;
            blend += c * w;
            wb += w;
            float ww = exp(-dot(off, off) * 0.8 / float(uBlock * uBlock));
            wide += c * ww;
            wideW += ww;
            lookC[m] = c;
            lookAt[m++] = at;
            if (d < 1e29) {
                float o = w * (1.0 - c.a);
                dSum += d * o;
                dW += o;
            }
        }
    vec4 now = wb > 0.0 ? blend / wb : vec4(0.0, 0.0, 0.0, 1.0);
    float nowD = dW > 1e-5 ? dSum / dW : 1e30;
    // A picture that has only just begun starts soft: exact pixels among guessed ones would
    // stand out as a grid of dots, on blocks.
    vec4 soft = wideW > 0.0 ? wide / wideW : now;
    float softD = nowD;
    if (fresh) {
        now = mine;
        nowD = mineD;
    } else if (wb == 0.0 && spareW > 0.0) {
        // Nothing around here ended on the same surface, as in the one row of pixels at the
        // horizon. With no past either, that row would show no clouds at all: a thin line.
        now = vec4(spare.rgb, spareT) / spareW;
        nowD = spareW - spareT > 1e-5 ? spare.a / (spareW - spareT) : 1e30;
        soft = now;
        softD = nowD;
    }

    vec4 col = soft;
    float dist = softD, looks = 1.0;
    if (uHistory == 1) {
        // Where this bit of cloud was in the last picture.
        float tRef = nowD < 1e29 ? nowD : dW > 1e-5 ? dSum / dW : min(tScene, 40000.0);
        vec3 prevRel = uToPrev * (rd * tRef) + uPrevShift;
        vec4 pc = uPrevViewProj * vec4(prevRel, 1.0);
        vec2 puv = pc.xy / max(pc.w, 1e-6) * 0.5 + 0.5;
        // (A little way out will do, or the rim of the picture would never have a past.)
        vec2 rim = 3.0 / uViewport.xy;
        if (pc.w > 0.0 && all(greaterThan(puv, -rim)) && all(lessThan(puv, 1.0 + rim))) {
            puv = clamp(puv, 0.5 / uViewport.xy, 1.0 - 0.5 / uViewport.xy);
            vec4 info = texelFetch(uPrevInfo, clamp(ivec2(puv * uViewport.xy), ivec2(0), pxMax), 0);
            float hd = info.r >= NONE * 0.99 ? 1e30 : info.r * 1000.0;
            float hs = info.g >= NONE * 0.99 ? 1e30 : info.g * 1000.0;
            float motion = length((puv - vUV) * uViewport.xy), moved = length(prevRel) - tRef;
            // It must not come from behind what stands here now, nor have been cut
            // off by something that has moved out of the way.
            bool behind = hd < 1e29 && hd > limit + max(moved, 0.0) + 0.02 * hd;
            bool cut = hs < 1e29 && hs < min(tRef, tScene) * 0.93 - 3.0;
            // Nor seen before a different ground: hills sharpen a moment after one arrives, and
            // the fog that lay where they stand now would fade out slowly, in a grid of dots.
            // (While the view moves, the limits below see to that.)
            bool changed = motion < 0.2 && abs(hs - (tScene + moved)) > tScene * (0.004 + 0.05 * motion) + 3.0;
            if (!behind && !cut && !changed && info.b > 0.5) {
                if (info.b < 1.5 && (fresh || wb > 0.0)) {
                    now = fresh ? mix(soft, mine, 0.5) : soft;
                    if (nowD > 1e29) nowD = softD;
                }
                vec4 past = motion < 0.002 ? texelFetch(uPrevCol, px, 0) : max(sharpFetch(puv), vec4(0.0));
                past.a = min(past.a, 1.0);
                float rough = 0.0;
                if (n > 2.5) {
                    // While the view moves, keep it within what can be seen around here. (Not at
                    // rest: now and then all the looks around agree by chance, and would wipe
                    // out what the frames before had gathered: dark specks in bright cloud.)
                    vec4 mean = sum / n, dev = sqrt(max(sum2 / n - mean * mean, vec4(0.0)));
                    float slack = mix(3.0, 1.3, smoothstep(0.5, 5.0, motion));
                    rough = smoothstep(0.04, 0.3, dev.a); // looks that disagree: a thin edge, better smoothed
                    // (In the thick of a cloud what is far brighter or darker than all of them is out of
                    // date for certain: a storm has come up there. Not at an edge, where they may all have
                    // missed the cloud, or hit it, by chance.)
                    vec3 most = dev.rgb * 3.0 + mean.rgb * 0.6 + 0.02;
                    past.rgb = mix(past.rgb, within(past, mean, vec4(most, 1.0)).rgb, smoothstep(0.3, 0.08, max(mean.a, past.a)));
                    past = mix(past, within(past, mean, dev * slack + 0.004), smoothstep(0.2, 2.0, motion));
                }
                looks = min(info.b + (fresh ? 1.0 : 0.0), 20.0);
                float least = mix(uBlock == 2 ? 0.05 : 0.07, 0.3, max(smoothstep(1.0, 8.0, motion), 0.6 * turning));
                float k = fresh ? max(1.0 / looks, least) : wb > 0.0 ? max(0.25 / (info.b * info.b), 0.008 + 0.06 * max(rough, turning)) : 0.0;
                col = mix(past, now, k);
                if (fresh && m >= 3) {
                    // Pixels that take their turn together remember together: when the clouds change
                    // at a stroke, each of these sets is left with an error of its own, which shows as
                    // a mesh until it has faded. What all looks around here are off by, more than
                    // chance would have it, is such an error: put it right at once. (Noise differs
                    // from look to look and is averaged away as ever.)
                    vec4 off[5], mean = vec4(0.0), var = vec4(0.0);
                    for (int i = 0; i < m; i++) {
                        off[i] = lookC[i] - (motion < 0.002 ? texelFetch(uPrevCol, lookAt[i], 0) : textureLod(uPrevCol, puv + vec2(lookAt[i] - px) / uViewport.xy, 0.0));
                        mean += off[i] / float(m);
                    }
                    for (int i = 0; i < m; i++) var += (off[i] - mean) * (off[i] - mean) / float(m - 1);
                    const vec4 weigh = vec4(0.3, 0.5, 0.2, 0.0);
                    vec2 sure = smoothstep(vec2(2.0), vec2(4.0), vec2(abs(dot(mean, weigh)), abs(mean.a)) / sqrt(vec2(dot(var, weigh), var.a) / float(m) + 1e-9));
                    col = max(col + mean * vec4(vec3(sure.x), sure.y) * max(0.75 - k, 0.0), vec4(0.0));
                    col.a = min(col.a, 1.0);
                }
                float a = (1.0 - past.a) * (1.0 - k), b = (1.0 - now.a) * k;
                if (hd > 1e29) a = 0.0;
                if (nowD > 1e29) b = 0.0;
                dist = a + b > 1e-5 ? ((a > 0.0 ? hd * a : 0.0) + (b > 0.0 ? nowD * b : 0.0)) / (a + b) : 1e30;
            }
        }
    }
    // Next to nothing there: then there is no distance to remember either.
    if (1.0 - col.a < 0.0015 && max(col.r, max(col.g, col.b)) < 1e-4) dist = 1e30;
    else dist = min(dist, tScene);
    outCol = col;
    outInfo = vec4(dist > 1e29 ? NONE : dist * 0.001, tScene > 5e7 ? NONE : tScene * 0.001, looks, 0.0);
}
