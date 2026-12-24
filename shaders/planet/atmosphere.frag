// Single-scattering atmosphere with aerial perspective over the rendered scene,
// plus a weather cloud layer composited at its altitude. Uses dual-source
// blending: result = inscatter + scene * transmittance.
#include "common/common.glsl"
#include "planet/atmo_common.glsl"
#include "planet/shadows.glsl"
#include "planet/haze.glsl"

uniform int uHazeOn;             // the camera is in the air: haze from the shared grid
uniform sampler3D uHazeL;        // light scattered in up to a distance ...
uniform sampler3D uHazeT;        // ... and transmittance to there
uniform float uHazeFar;

in vec2 vUV;
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outTrans;

uniform sampler2D uDepth;
uniform vec3 uCenterRel;      // planet centre relative to the camera (world, m)
uniform vec3 uSunColor;
uniform float uSunIrr;
uniform float uGone;          // 0..1: how far the sky of a giant has taken over (giant/show.frag)
uniform samplerCube uElevCube;   // ground level for the weather: cloud bases rise over highlands
uniform int uHasElev;
uniform vec3 uCloudColor;
uniform float uTime;
uniform int uSteps;
uniform int uAtmoDebug;
uniform sampler2D uCloudVol;     // rgb light (unit sun), a transmittance
uniform sampler2D uCloudDist;    // metres to the cloud
uniform sampler2D uCloudGlow;    // light of lightning in them, and opacity: of one pixel of every ...
uniform int uGlowBlock;          // ... so many across and down (0: no lightning now),
uniform ivec2 uGlowSub;          // this one of each


#include "planet/high_clouds.glsl"
#include "planet/cloud_far.glsl"

// About the height of the cloud tops around a point (body frame).
float cloudField(vec3 pb, float viewDist) {
    vec3 up = normalize(pb);
    vec4 W = cloudsAt(up, max(log2(viewDist * pxRad() / (uAtmR * 0.00153)), 0.0));
    float foot = viewDist * pxRad();
    cloudBanks(up * uCloudR, uHighDrift, foot, W);
    vec2 k = farKind(W);
    return k.x + k.y * 0.6 + (farShape(pb + uHighDrift + gWarp + up * cloudTop(k.y) * uCloudThick * 0.4, k.y, foot).x - 0.5) * 0.5;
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
    // (Less and less with distance, or decks would look like embossed leather.)
    float strong = mix(0.4, 1.0, cloudKept(viewDist * pxRad(), 0.0));
    return clamp(1.0 - (rise * 0.9 + max(rise2, 0.0) * 0.4) * lowSun * strong, 0.3, 1.35);
}

vec3 cloudLight(vec3 pw, vec3 rd, float dens, float relief) {
    vec3 up = normalize(pw);
    float mu = dot(up, uSunDir);
    vec3 T = uHasAtm == 1 ? transmittanceToTop(length(pw), mu) : vec3(1.0);
    vec3 pb = transpose(uBodyRot) * pw;
    vec3 sb = transpose(uBodyRot) * uSunDir;
    // Self shadowing: thicker cloud towards the sun.
    float towards = cloudsAt(normalize(pb + sb * uCloudThick * 3.0), 2.0).r;
    float shade = exp(-towards * 1.6) * 0.65 + 0.35;
    float cosT = dot(rd, uSunDir);
    float phase = 0.84 + 0.6 * pow(max(cosT, 0.0), 8.0);
    float day = smoothstep(-0.08, 0.15, mu);
    float below = smoothstep(0.0, -0.3, dot(rd, up)); // looking down at the top
    float thick = mix(0.45, 1.0, below) * mix(1.0, 0.75, dens);
    // Normalised to unit sun irradiance; the caller applies the sun colour and intensity.
    vec3 direct = T * day * phase * shade * thick * relief * max(mu * 0.7 + 0.3, 0.0) / PI;
    vec3 amb = mix(skyAmbient(length(pw), mu), overcastAmbient(length(pw), mu), 0.5) * 0.9;
    return uCloudColor * (direct + amb);
}

// The main cloud layer seen from afar, as a sheet: light times opacity, and opacity.
vec4 flatCloud(vec3 pc, vec3 rd, float tc) {
    // With volumetric clouds the layer only covers the far range they fade out in.
    float fade = uVolClouds == 1 ? 1.0 - cloudVolume(tc, dot(normalize(uCenterRel), rd)) : 1.0;
    if (fade <= 0.0) return vec4(0.0);
    float dens = 1.0;
    if (uOpaqueDeck == 0) {
        vec3 pb = transpose(uBodyRot) * pc, up = normalize(pb);
        // (Pixel footprint over the weather map's texel, pi/2 R / 1024.)
        vec4 W = cloudsAt(up, max(log2(tc * pxRad() / (uAtmR * 0.00153)), 0.0));
        float base = uCloudR + (uHasElev == 1 ? max(textureLod(uElevCube, up, 0.0).r + 700.0 - (uCloudR - uAtmR), 0.0) : 0.0);
        dens = farClouds(pb, transpose(uBodyRot) * rd, base, W, tc * pxRad() / sqrt(max(abs(dot(up, transpose(uBodyRot) * rd)), 0.1)));
    }
    float alpha = dens * fade;
    if (alpha <= 0.002) return vec4(0.0);
    vec3 cl = cloudLight(pc, rd, dens, uOpaqueDeck == 1 ? 1.0 : cloudRelief(pc, tc));
    vec3 pcb = transpose(uBodyRot) * pc;
    if (uOpaqueDeck == 0 && dens > 0.4) {
        // A deck is not of one thickness: folds and thinner places, brighter and greyer.
        vec3 q = (pcb + uHighDrift + gWarp) * vec3(1.0, 1.0, 1.5);
        float foot = tc * pxRad(), folds = hcNoise(q, 688000.0, foot) * 0.4 + hcNoiseG(q, 344000.0, foot) * 0.45 + hcNoise(q.yzx, 86000.0, foot) * 0.35 + hcNoiseG(q, 43000.0, foot) * 0.2 - 0.7;
        cl *= mix(1.0, clamp(0.97 + 0.95 * folds, 0.72, 1.12), smoothstep(0.4, 0.9, dens));
    }
    if (uOpaqueDeck == 1) {
        // Darker, yellower bands where something in the clouds soaks up violet.
        float m = cloudsAt(normalize(pcb), max(log2(tc * pxRad() / (uAtmR * 0.00153)), 0.0)).r;
        cl *= mix(vec3(0.66, 0.53, 0.34), vec3(1.1, 1.08, 1.05), smoothstep(0.15, 0.85, m));
    }
    // Lightning shows the cloud's own structure, lit from inside.
    for (int f = 0; f < uFlashCount; f++)
        cl += uFlashCol * uFlashes[f].w * 1.2 * exp(-length(pcb - uFlashes[f].xyz) / 9000.0) * (0.25 + 0.75 * dens * dens);
    return vec4(cl * alpha, alpha);
}

// Haze between the camera and a distance t along this pixel's ray, from the grid.
vec2 gHazeSpan = vec2(0.0, 1.0);
void hazeTo(float t, out vec3 l, out vec3 T) {
    float n = float(textureSize(uHazeL, 0).z);
    float s = (uHazeOuter == 1 ? 1.0 - sqrt(1.0 - clamp((t - gHazeSpan.x) / max(gHazeSpan.y - gHazeSpan.x, 1.0), 0.0, 1.0))
                               : pow(clamp(t / uHazeFar, 0.0, 1.0), 1.0 / 3.0)) * n; // slices crossed
    vec3 q = vec3(vUV, (max(s, 1.0) - 0.5) / n);
    float near = min(s, 1.0);
    l = textureLod(uHazeL, q, 0.0).rgb * near;
    T = mix(vec3(1.0), textureLod(uHazeT, q, 0.0).rgb, near);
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
        // (From cloud_resolve.frag, pixel for pixel.)
        float km = texelFetch(uCloudDist, ivec2(gl_FragCoord.xy), 0).r;
        if (km < 59000.0) {
            tvol = min(km * 1000.0, tScene * 0.9999);
            cvol = texelFetch(uCloudVol, ivec2(gl_FragCoord.xy), 0);
            if (uGlowBlock > 0) {
                // (Smoothed over the nearest looks: this frame's are all there is.)
                vec2 at = (gl_FragCoord.xy - 0.5 - vec2(uGlowSub)) / float(uGlowBlock) + 0.5, px = 1.0 / vec2(textureSize(uCloudGlow, 0));
                vec4 g = textureLod(uCloudGlow, at * px, 0.0) * 0.2;
                for (int k = 0; k < 4; k++) g += textureLod(uCloudGlow, (at + vec2((k & 1) * 2 - 1, (k >> 1) * 2 - 1) * 0.9) * px, 0.0) * 0.2;
                cvol.rgb += g.rgb * ((1.0 - cvol.a) / max(g.a, max(1.0 - cvol.a, 0.02) * 0.5));
            }
        }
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
            float ty = cloudsAt(db, 2.0).g;
            float top = fromAbove ? uCloudThick * (uOpaqueDeck == 1 ? 0.2 : 0.1 + 0.15 * smoothstep(0.28, 0.55, ty) + 0.7 * smoothstep(0.55, 0.97, ty)) : 0.0;
            vec2 t2 = sphereHit(ro, rd, uCloudR + lift + top);
            if (c == 0) tcs.x = t2.x; else tcs.y = t2.y;
        }
        if (tcs.x > t0 && tcs.x < tEnd) tc0 = tcs.x;
        if (tcs.y > t0 && tcs.y < tEnd) tc1 = tcs.y;
        if (tc0 > 1e29 && tc1 < 1e29) { tc0 = tc1; tc1 = 1e30; }
    }

    // Everything thin enough to composite at one distance, nearest first: the
    // volumetric clouds, and the layers above them.
    float evT[7];
    vec4 evC[7]; // light times opacity, opacity
    int evN = 0;
    if (tvol < 1e29) {
        evT[0] = tvol;
        evC[0] = vec4(cvol.rgb, 1.0 - cvol.a);
        evN = 1;
    }
    if (uHasHigh == 1) {
        for (int k = 0; k < 2; k++) {
            vec2 th = sphereHit(ro, rd, k == 0 ? uHighR.x : uHighR.y);
            for (int c = 0; c < 2; c++) {
                float te = c == 0 ? th.x : th.y;
                if (te <= t0 || te >= tEnd || te > 1.5e6 + length(ro)) continue;
                if (cvol.a < 0.02 && te > tvol * 1.2) continue; // hidden
                vec4 h = highCloud(k, ro + rd * te, te, rd);
                if (tvol < 1e29) {
                    // The volumetric cloud has one distance but real depth: where the
                    // layer runs through it, ease it from in front to behind.
                    float w = smoothstep(0.6, 1.2, te / tvol);
                    // (It keeps its own distance, for the haze before it; what lies behind the
                    // cloud in the list is dimmed by it there, so take that out here.)
                    h *= mix(1.0, cvol.a, w) / (te > tvol ? max(cvol.a, 0.02) : 1.0);
                    h *= min(1.0, 0.97 / max(h.a, 1e-3));
                }
                if (h.a < 0.003 && h.r < 1e-5) continue;
                int at = evN++;
                while (at > 0 && evT[at - 1] > te) { evT[at] = evT[at - 1]; evC[at] = evC[at - 1]; at--; }
                evT[at] = te;
                evC[at] = h;
            }
        }
    }
    int ev = 0;

    // From space the grid serves the disc, but for its rim, where a cell of it is too coarse.
    bool grid = uHazeOn == 1;
    if (grid && uHazeOuter == 1) {
        float tc = -dot(ro, rd);
        vec3 pc = ro + rd * tc;
        gHazeSpan = hazeSpan(ro, rd);
        grid = tg.x > 0.0 && tg.x < 1e29 && uAtmR - length(pc) > 4.0 * tc * uHazeSoft;
    }
    if (grid) {
        // Far flat clouds join the list.
        for (int c = 0; c < 2; c++) {
            float tc = c == 0 ? tc0 : tc1;
            if (tc > 1e29) continue;
            vec4 f = flatCloud(ro + rd * tc, rd, tc);
            if (f.a < 0.002) continue;
            int at = evN++;
            while (at > 0 && evT[at - 1] > tc) { evT[at] = evT[at - 1]; evC[at] = evC[at - 1]; at--; }
            evT[at] = tc;
            evC[at] = f;
        }
        vec3 sum = vec3(0.0), seen = vec3(0.0), air = vec3(1.0);
        float through = 1.0;
        for (int k = 0; k <= evN; k++) {
            vec3 l;
            hazeTo(k < evN ? min(evT[k], tEnd) : tEnd, l, air);
            sum += through * max(l - seen, vec3(0.0));
            seen = l;
            if (k < evN) {
                sum += through * air * evC[k].rgb;
                through *= 1.0 - evC[k].a;
            }
        }
        sum *= 1.05; // rough multiple scattering boost
        outColor = vec4(min(sum * uSunIrr * uSunColor * exposure(), vec3(2e4)) * (1.0 - uGone), 1.0);
        outTrans = vec4(uAtmoDebug == 1 ? vec3(0.0) : mix(air * through, vec3(1.0), uGone), 1.0);
        return;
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
    // Concentrate samples near the camera when it is inside the atmosphere, and near the ground,
    // where the air is thick, when it looks down from outside: that takes fewer of them.
    bool inside = length(ro) < uAtmTop, down = !inside && min(tScene, tGround) < t1;
    if (down) N = min(N, int(mix(12.0, 28.0, smoothstep(2.0, 10.0, seg / (uAtmTop - uAtmR)))));
    float tPrev = t0;
    int cloudsDone = 0;
    float open = 1.0, lit = 1.0;
    for (int i = 0; i < N; i++) {
        float s1 = (float(i) + 1.0) / float(N);
        float sm = (float(i) + jitter) / float(N);
        float tn = t0 + seg * (inside ? s1 * s1 : down ? s1 * (2.0 - s1) : s1);
        float t = t0 + seg * (inside ? sm * sm : down ? sm * (2.0 - sm) : sm);
        float dt = tn - tPrev;
        tPrev = tn;
        vec3 ext, scat;
        hazeStep(ro, rd, t, dt, sunBs, rdB, cosT, pR, pM, (i & 1) == 0, lit, open, ext, scat);
        vec3 stepT = exp(-ext * dt);
        // Integrate in-scattering analytically over the step.
        vec3 src = scat / max(ext, vec3(1e-12));
        float from = tn - dt;
        while (ev < evN && evT[ev] <= tn) {
            // Clouds stand inside this step: split it at their distance. (Put at its
            // end, a cloud gained or lost a whole step of haze from one pixel to the
            // next: speckled edges.)
            vec3 Tf = exp(-ext * clamp(evT[ev] - from, 0.0, dt));
            L += Tv * src * (1.0 - Tf);
            Tv *= Tf;
            L += Tv * evC[ev].rgb;
            Tv *= 1.0 - evC[ev].a;
            stepT = min(stepT / max(Tf, vec3(1e-6)), vec3(1.0));
            from = max(evT[ev], from);
            ev++;
        }
        L += Tv * src * (1.0 - stepT);
        Tv *= stepT;
        // Composite the cloud layer where the ray crosses it.
        for (int c = 0; c < 2; c++) {
            float tc = c == 0 ? tc0 : tc1;
            if (cloudsDone > c || tc > tn) continue;
            cloudsDone = c + 1;
            vec3 pc = ro + rd * tc;
            vec4 f = flatCloud(pc, rd, tc);
            L += Tv * f.rgb;
            Tv *= 1.0 - f.a;
        }
    }
    for (; ev < evN; ev++) { // beyond the last step
        L += Tv * evC[ev].rgb;
        Tv *= 1.0 - evC[ev].a;
    }
    // Rough multiple scattering boost.
    L *= 1.05;
    outColor = vec4(min(L * uSunIrr * uSunColor * exposure(), vec3(2e4)) * (1.0 - uGone), 1.0);
    outTrans = vec4(uAtmoDebug == 1 ? vec3(0.0) : mix(Tv, vec3(1.0), uGone), 1.0);
}
