// Single-scattering atmosphere with aerial perspective over the rendered scene,
// plus a weather cloud layer composited at its altitude. Uses dual-source
// blending: result = inscatter + scene * transmittance.
#include "common/common.glsl"
#include "planet/atmo_common.glsl"
#include "planet/shadows.glsl"

in vec2 vUV;
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outTrans;

uniform sampler2D uDepth;
uniform vec3 uCenterRel;      // planet centre relative to the camera (world, m)
uniform vec3 uSunDir;         // world
uniform vec3 uSunColor;
uniform float uSunIrr;
uniform mat3 uBodyRot;
uniform int uHasClouds;
uniform float uCloudR;
uniform samplerCube uElevCube;   // ground level for the weather: cloud bases rise over highlands
uniform int uHasElev;
uniform float uCloudThick;
uniform vec3 uCloudColor;
uniform int uOpaqueDeck;
uniform samplerCube uClouds;
uniform sampler3D uNoise3D;
uniform float uTime;
uniform int uSteps;
uniform int uAtmoDebug;
uniform int uFlashCount;         // lightning lighting the cloud layer from inside
uniform vec4 uFlashes[8];        // xyz body-frame position (m), w strength
uniform int uVolClouds;          // 1: volumetric clouds from the half-resolution pass
uniform sampler2D uCloudVol;     // rgb light (unit sun), a transmittance
uniform sampler2D uCloudDist;    // metres to the cloud

vec2 sphereHit(vec3 ro, vec3 rd, float R) {
    // Numerically stable: closest approach first.
    float tc = -dot(ro, rd);
    vec3 pc = ro + rd * tc;
    float d2 = dot(pc, pc);
    float R2 = R * R;
    if (d2 > R2) return vec2(1e30, -1e30);
    float s = sqrt(R2 - d2);
    return vec2(tc - s, tc + s);
}

// Cloud cover with finer structure, unsaturated: about the height of the tops.
float cloudField(vec3 pb, float viewDist) {
    vec4 W = textureLod(uClouds, normalize(pb), max(log2(viewDist * 0.0013 / (uAtmR * 0.00153)), 0.0));
    float foot = viewDist * 0.0013 * 128.0;
    float wide = textureLod(uNoise3D, pb / 420000.0, max(log2(foot / 420000.0), 0.0)).g * 0.6 +
                 textureLod(uNoise3D, pb / 130000.0, max(log2(foot / 130000.0), 0.0)).b * 0.4;
    return W.r + W.g * 0.6 + (wide - 0.5) * 0.9;
}

// How the cloud tops face the sun: below 1 in the shade of higher cloud towards
// it, above 1 on slopes turned to it. Low sun picks out the most relief.
float cloudRelief(vec3 pw, float viewDist) {
    vec3 pb = transpose(uBodyRot) * pw;
    vec3 sb = transpose(uBodyRot) * uSunDir;
    vec3 up = normalize(pb);
    float mu = dot(up, sb);
    vec3 side = sb - up * mu;
    float len = length(side);
    if (len < 1e-3) return 1.0;
    float step1 = clamp(viewDist * 0.005, 3000.0, 60000.0);
    float h0 = cloudField(pb, viewDist);
    float rise = cloudField(pb + side / len * step1, viewDist) - h0;
    float rise2 = cloudField(pb + side / len * step1 * 3.0, viewDist * 2.0) - h0;
    float lowSun = 1.0 + 1.5 * (1.0 - clamp(mu, 0.0, 1.0));
    return clamp(1.0 - (rise * 0.9 + max(rise2, 0.0) * 0.4) * lowSun, 0.3, 1.35);
}

float cloudDensityAt(vec3 pw, float viewDist) {
    vec3 pb = transpose(uBodyRot) * pw;
    vec3 d = normalize(pb);
    // Pixel footprint (~0.0013 rad) over the weather map's texel (pi/2 R / 1024).
    float base = textureLod(uClouds, d, max(log2(viewDist * 0.0013 / (uAtmR * 0.00153)), 0.0)).r;
    if (uOpaqueDeck == 1) return 1.0;
    float near = 1.0 - smoothstep(30000.0, 600000.0, viewDist);
    float near2 = 1.0 - smoothstep(5000.0, 60000.0, viewDist);
    float foot = viewDist * 0.0013 * 128.0;
    float det = textureLod(uNoise3D, pb / 30000.0, max(log2(foot / 30000.0), 0.0)).r * 0.55 +
                textureLod(uNoise3D, pb / 7000.0, max(log2(foot / 7000.0), 0.0)).g * 0.3 +
                textureLod(uNoise3D, pb / 1800.0, max(log2(foot / 1800.0), 0.0)).b * 0.15 * near2;
    // Farther out, ragged edges and gaps on scales that still show from orbit.
    float wide = textureLod(uNoise3D, pb / 420000.0, max(log2(foot / 420000.0), 0.0)).g * 0.55 +
                 textureLod(uNoise3D, pb / 130000.0, max(log2(foot / 130000.0), 0.0)).b * 0.45;
    float c = base + (det - 0.5) * 0.6 * near + (wide - 0.5) * 0.7 * (1.0 - 0.6 * near);
    return smoothstep(0.3, 0.78, c);
}

vec3 cloudLight(vec3 pw, vec3 rd, float dens, float relief) {
    vec3 up = normalize(pw);
    float mu = dot(up, uSunDir);
    vec3 T = uHasAtm == 1 ? transmittanceToTop(length(pw), mu) : vec3(1.0);
    vec3 pb = transpose(uBodyRot) * pw;
    vec3 sb = transpose(uBodyRot) * uSunDir;
    // Self shadowing: thicker cloud towards the sun.
    float towards = textureLod(uClouds, normalize(pb + sb * uCloudThick * 3.0), 2.0).r;
    float shade = exp(-towards * 1.6) * 0.65 + 0.35;
    float cosT = dot(rd, uSunDir);
    float phase = 0.75 + 0.6 * pow(max(cosT, 0.0), 8.0);
    float day = smoothstep(-0.08, 0.15, mu);
    float below = smoothstep(0.0, -0.3, dot(rd, up)); // looking down at the top
    float thick = mix(0.45, 1.0, below) * mix(1.0, 0.75, dens);
    // Normalised to unit sun irradiance; the caller applies the sun colour and intensity.
    vec3 direct = T * day * phase * shade * thick * relief * max(mu * 0.7 + 0.3, 0.0) / PI;
    vec3 amb = skyAmbient(length(pw), mu) * 0.9;
    return uCloudColor * (direct + amb);
}

void main() {
    vec2 ndc = vUV * 2.0 - 1.0;
    vec3 rd = rayDirFromNdc(ndc);
    vec3 ro = -uCenterRel;
    vec2 tt = sphereHit(ro, rd, uAtmTop);
    if (tt.y < 0.0 || tt.x > tt.y) discard;
    float t0 = max(tt.x, 0.0), t1 = tt.y;
    float d = texelFetch(uDepth, ivec2(gl_FragCoord.xy), 0).r;
    vec3 fwd = -vec3(uView[0][2], uView[1][2], uView[2][2]);
    float tScene = d > 0.0 ? viewZFromDepth(d) / max(dot(rd, fwd), 1e-4) : 1e30;
    vec2 tg = sphereHit(ro, rd, uAtmR * 0.9995);
    float tGround = tg.x > 0.0 ? tg.x : 1e30;
    float tEnd = min(t1, min(tScene, tGround));
    if (tEnd <= t0) discard;

    // Volumetric clouds: composited once, at their distance, unless the scene
    // surface at this pixel is in front of them.
    vec4 cvol = vec4(0.0, 0.0, 0.0, 1.0);
    float tvol = 1e30;
    if (uVolClouds == 1) {
        // Nearest cloud among the half-resolution texels the colour is filtered
        // from, so cloud edges blend instead of switching in 2x2 blocks.
        vec2 hc = gl_FragCoord.xy * 0.5 - 0.5;
        ivec2 h0 = ivec2(floor(hc));
        ivec2 hmax = textureSize(uCloudDist, 0) - 1;
        for (int j = 0; j < 2; j++)
            for (int i = 0; i < 2; i++) tvol = min(tvol, texelFetch(uCloudDist, clamp(h0 + ivec2(i, j), ivec2(0), hmax), 0).r);
        if (tvol < 1e29 && tvol < tScene * 1.02) {
            // A small tent filter takes out what is left of the ray jitter.
            vec2 o = 0.6 / vec2(textureSize(uCloudVol, 0));
            cvol = 0.25 * (texture(uCloudVol, vUV + vec2(o.x, o.y)) + texture(uCloudVol, vUV + vec2(-o.x, o.y)) +
                           texture(uCloudVol, vUV + vec2(o.x, -o.y)) + texture(uCloudVol, vUV + vec2(-o.x, -o.y)));
        } else tvol = 1e30;
    }

    // Cloud shell crossings inside the segment.
    float tc0 = 1e30, tc1 = 1e30;
    if (uHasClouds == 1) {
        vec2 tcs = sphereHit(ro, rd, uCloudR);
        // From above, the layer is the cloud tops (tall storm clouds reach far up);
        // from below, the bases. Both rise over high ground. One refinement.
        bool fromAbove = length(ro) > uCloudR + uCloudThick * 0.5;
        for (int c = 0; c < 2; c++) {
            float tc = c == 0 ? tcs.x : tcs.y;
            if (tc > 1e29 || tc < -1e29) continue;
            vec3 db = transpose(uBodyRot) * normalize(ro + rd * tc);
            float lift = uHasElev == 1 ? max(textureLod(uElevCube, db, 0.0).r + 700.0 - (uCloudR - uAtmR), 0.0) : 0.0;
            float top = fromAbove ? uCloudThick * mix(0.2, 1.0, textureLod(uClouds, db, 2.0).g) : 0.0;
            vec2 t2 = sphereHit(ro, rd, uCloudR + lift + top);
            if (c == 0) tcs.x = t2.x; else tcs.y = t2.y;
        }
        if (tcs.x > t0 && tcs.x < tEnd) tc0 = tcs.x;
        if (tcs.y > t0 && tcs.y < tEnd) tc1 = tcs.y;
        if (tc0 > 1e29 && tc1 < 1e29) { tc0 = tc1; tc1 = 1e30; }
    }

    float jitter = interleavedGradientNoise(gl_FragCoord.xy);
    float cosT = dot(rd, uSunDir);
    float pR = phaseRayleigh(cosT), pM = phaseMie(cosT, uMieG);
    vec3 L = vec3(0.0);
    vec3 Tv = vec3(1.0);
    vec3 sunBs = transpose(uBodyRot) * uSunDir, rdB = transpose(uBodyRot) * rd;
    float seg = tEnd - t0;
    // Short rays (nearby ground) need few steps.
    int N = clamp(int(float(uSteps) * (0.3 + 0.7 * smoothstep(3000.0, 80000.0, seg))), 8, uSteps);
    // Concentrate samples near the camera when it is inside the atmosphere.
    bool inside = length(ro) < uAtmTop;
    float tPrev = t0;
    int cloudsDone = 0;
    float open = 1.0;
    for (int i = 0; i < N; i++) {
        float s1 = (float(i) + 1.0) / float(N);
        float sm = (float(i) + jitter) / float(N);
        float tn = inside ? t0 + seg * s1 * s1 : t0 + seg * s1;
        float t = inside ? t0 + seg * sm * sm : t0 + seg * sm;
        float dt = tn - tPrev;
        tPrev = tn;
        vec3 p = ro + rd * t;
        float r = length(p);
        float h = max(r - uAtmR, 0.0);
        float dR = exp(-h / uHR), dM = exp(-h / uHM), dO = ozoneProfile(h);
        vec3 ext = uBetaR * dR + (uBetaM + uBetaMA) * dM + uBetaO * dO;
        float mu = dot(p / r, uSunDir);
        vec3 Ts = transmittanceToTop(r, mu);
        vec3 pbs = transpose(uBodyRot) * p;
        // Cloud overhead (towards the sun) shades the air under it and replaces the
        // sunlight there with grey: overcast is not blue, and gaps let beams through.
        float lit = 1.0;
        if (uHasClouds == 1 && uOpaqueDeck == 0 && r < uCloudR) {
            vec2 cs = cloudShadowTap(pbs, sunBs, uCloudR, uCloudThick, false);
            lit = 0.06 + 0.94 * cs.x;
            if (cs.y < 1.0) { // beyond the maps: from the weather map
                vec3 pcs = p + uSunDir * ((uCloudR - r) / max(mu, 0.15));
                float cov = textureLod(uClouds, transpose(uBodyRot) * pcs, max(log2(t * 0.0013 / (uAtmR * 0.00153)), 0.0)).r;
                lit = mix(1.0 - 0.92 * smoothstep(0.2, 0.85, cov), lit, cs.y);
            }
        }
        // Mountains cast their shadows through the haze, moons on all the air.
        if ((i & 1) == 0) open = terrainShadowAir(rdB * t);
        vec3 ecl = eclipse(pbs, sunBs);
        // Direct light scattered once, plus light arriving from the whole sky (it
        // has scattered before): that is what whitens the horizon and far haze.
        vec3 J = skyAmbientT(mu > 0.02 ? Ts : transmittanceToTop(r, 0.02), mu);
        J = mix(vec3(dot(J, vec3(0.3, 0.5, 0.2))) * 0.8, J * 0.35, lit);
        vec3 scat = ((uBetaR * dR * pR + uBetaM * dM * pM) * Ts * lit * open + (uBetaR * dR + uBetaM * dM) * J) * max(ecl, vec3(0.003));
        // Rain shafts below the cloud base: grey curtains, lit mostly by the sky
        // since the cloud above shades them.
        if (uHasClouds == 1 && uOpaqueDeck == 0 && uVolClouds == 0 && r < uCloudR) {
            vec3 pb = transpose(uBodyRot) * p;
            vec4 Wr = textureLod(uClouds, pb / r, max(log2(t * 0.0013 / (uAtmR * 0.00153)), 0.0));
            // Heavy rain: ~3e-4 /m, about 10 km visibility.
            float rainExt = Wr.b * Wr.b * 3.5e-4 * smoothstep(uAtmR - 200.0, uCloudR, r + 300.0);
            if (rainExt > 0.0) {
                float overcast = smoothstep(0.3, 0.9, Wr.r);
                vec3 skyL = skyAmbient(r, mu);
                float grey = dot(skyL, vec3(0.3, 0.5, 0.2));
                ext += vec3(rainExt);
                scat += vec3(rainExt * 0.8) * (Ts * (1.0 - 0.9 * overcast) * 0.05 + vec3(grey) * (1.0 - 0.75 * overcast));
            }
        }
        vec3 stepT = exp(-ext * dt);
        // Integrate in-scattering analytically over the step.
        vec3 src = scat / max(ext, vec3(1e-12));
        if (tvol <= tn) {
            // The volumetric clouds stand inside this step: split it at their distance.
            // (Put at its end, a cloud gained or lost a whole step of haze from one
            // pixel to the next: speckled edges.)
            vec3 Tf = exp(-ext * clamp(tvol - (tn - dt), 0.0, dt));
            L += Tv * src * (1.0 - Tf);
            Tv *= Tf;
            L += Tv * cvol.rgb;
            Tv *= cvol.a;
            stepT = min(stepT / max(Tf, vec3(1e-6)), vec3(1.0));
            tvol = 1e30;
        }
        L += Tv * src * (1.0 - stepT);
        Tv *= stepT;
        // Composite the cloud layer where the ray crosses it.
        for (int c = 0; c < 2; c++) {
            float tc = c == 0 ? tc0 : tc1;
            if (cloudsDone > c || tc > tn) continue;
            cloudsDone = c + 1;
            vec3 pc = ro + rd * tc;
            float dens = cloudDensityAt(pc, tc);
            float graze = abs(dot(normalize(pc), rd));
            float alpha = clamp(dens * (uOpaqueDeck == 1 ? 1.0 : mix(1.0, 0.85, graze)), 0.0, 1.0);
            // With volumetric clouds the layer only covers the far range they fade out in.
            if (uVolClouds == 1) alpha *= smoothstep(80000.0, 300000.0, tc);
            if (alpha > 0.002) {
                vec3 cl = cloudLight(pc, rd, dens, uOpaqueDeck == 1 ? 1.0 : cloudRelief(pc, tc));
                vec3 pcb = transpose(uBodyRot) * pc;
                // Lightning shows the cloud's own structure, lit from inside.
                for (int f = 0; f < uFlashCount; f++)
                    cl += vec3(0.75, 0.8, 1.0) * uFlashes[f].w * exp(-length(pcb - uFlashes[f].xyz) / 9000.0) * (0.25 + 0.75 * dens * dens);
                L += Tv * cl * alpha;
                Tv *= 1.0 - alpha;
            }
        }
    }
    if (tvol < 1e29) { // beyond the last step
        L += Tv * cvol.rgb;
        Tv *= cvol.a;
    }
    // Rough multiple scattering boost.
    L *= 1.05;
    outColor = vec4(min(L * uSunIrr * uSunColor * exposure(), vec3(2e4)), 1.0);
    outTrans = vec4(uAtmoDebug == 1 ? vec3(0.0) : Tv, 1.0);
}
