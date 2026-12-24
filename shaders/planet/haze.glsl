// What the air does along a ray: extinction and in-scattered light (for unit
// sunlight) at one point. Shared by the full march (atmosphere.frag, from space)
// and by the grid that all pixels share when the camera is inside the air
// (haze_grid.comp). Uses the atmosphere pass's uniforms.
#ifndef HAZE_GLSL
#define HAZE_GLSL

#include "planet/cloud_type.glsl"

uniform vec3 uSunDir;         // world
uniform float uHazeSoft;      // angular size of what one lookup stands for (rad)
uniform mat3 uBodyRot;
uniform int uHasClouds;
uniform float uCloudR;
uniform float uCloudThick;
uniform int uOpaqueDeck;
uniform samplerCube uClouds;
uniform samplerCube uCloudsNext; // the map after it, and how far now lies between them
uniform float uWeatherMix;
vec4 cloudsAt(vec3 d, float lod) {
    vec4 W = textureLod(uClouds, d, lod);
    return uWeatherMix > 0.0 ? mix(W, textureLod(uCloudsNext, d, lod), uWeatherMix) : W;
}
uniform sampler3D uNoise3D;
uniform int uVolClouds;          // 1: volumetric clouds from the half-resolution pass
uniform float uDusty;            // desert worlds: extinction of a full dust storm at the ground (1/m)
uniform vec3 uDustCol;
uniform float uDustH;            // its scale height (m)
uniform float uHazeHumid;        // haze droplets swell in damp air: times the usual haze near the ground
uniform vec3 uHighDrift;     // drift with the wind (body frame, m, wrapped at 688 km)
uniform vec3 uChurn;         // how dust wells up through its pattern
#include "planet/lightning.glsl"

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

// Where the grid of haze begins and ends along a ray for a camera out in space: at the top of the
// air, and at the ground. (Rays that pass the ground by have no use for it.)
uniform int uHazeOuter;
vec2 hazeSpan(vec3 ro, vec3 rd) {
    vec2 air = sphereHit(ro, rd, uAtmTop), ground = sphereHit(ro, rd, uAtmR * 0.9995);
    return vec2(max(air.x, 0.0), ground.x < 1e29 ? ground.x : air.y);
}

// ro, rd: camera from the planet's centre and view ray (world); t: distance; dt: length of the step about it;
// sunBs, rdB: sun and ray in the body frame; pR, pM: phase functions; fresh:
// look the shadows up again (else keep lit and open from the last call).
void hazeStep(vec3 ro, vec3 rd, float t, float dt, vec3 sunBs, vec3 rdB, float cosT, float pR, float pM, bool fresh, inout float lit, inout float open,
              out vec3 ext, out vec3 scat) {
    vec3 p = ro + rd * t;
    float r = length(p);
    float h = max(r - uAtmR, 0.0);
    float dR = exp(-h / uHR), dM = exp(-h / uHM) * (1.0 + (uHazeHumid - 1.0) * exp(-h / 1600.0)), dO = ozoneProfile(h);
    ext = uBetaR * dR + (uBetaM + uBetaMA) * dM + uBetaO * dO;
    float mu = dot(p / r, uSunDir);
    vec3 Ts = transmittanceToTop(r, mu);
    vec3 pbs = transpose(uBodyRot) * p;
    // Cloud overhead (towards the sun) shades the air under it and replaces the
    // sunlight there with grey: overcast is not blue, and gaps let beams through.
    // (Every other step: it changes slowly along the ray.)
    // (A step may reach through their bases: as much of it is shaded as lies below. All or nothing
    // would draw rings on the sea far below, one for every slice of the grid.)
    float deep = max(dt * abs(dot(p / r, rd)), 1.0), below = clamp((uCloudR - r) / deep + 0.5, 0.0, 1.0);
    if (below <= 0.0) lit = 1.0;
    else if (fresh && uHasClouds == 1 && uOpaqueDeck == 0) {
        vec2 cs = cloudShadowTap(pbs * min(1.0, (uCloudR - 200.0) / r), sunBs, uCloudR, uCloudThick, false);
        lit = 0.06 + 0.94 * cs.x;
        if (cs.y < 1.0) { // beyond the maps: from the weather map
            vec3 pcs = p + uSunDir * (max(uCloudR - r, 0.0) / max(mu, 0.15));
            float hides = cloudHides(cloudsAt(transpose(uBodyRot) * pcs, max(log2(t * pxRad() / (uAtmR * 0.00153)), 0.0)));
            lit = mix(1.0 - 0.92 * hides, lit, cs.y);
        }
    }
    float sunny = mix(1.0, lit, below);
    // Mountains cast their shadows through the haze, moons on all the air.
    // (A place under the sea stands for the air right above it. Shaded by the ground itself, it would
    // darken what is looked up between it and the slice before: rings on the water.)
    float tl = r < uAtmR + 60.0 ? t - (uAtmR + 60.0 - r) / max(-dot(p / r, rd), 0.05) : t;
    if (fresh) open = tl > 0.0 ? terrainShadowAir(rdB * tl, t * uHazeSoft) : 1.0;
    vec3 ecl = vec3(1.0);
    if (uOccCount > 0) ecl = eclipse(pbs, sunBs);
    // Direct light scattered once, plus light arriving from the whole sky (it
    // has scattered before): that is what whitens the horizon and far haze.
    vec3 Tj = Ts;
    if (mu <= 0.02) Tj = transmittanceToTop(r, 0.02);
    vec3 J = skyAmbientT(Tj, mu);
    J = mix(vec3(dot(J, vec3(0.3, 0.5, 0.2))) * 0.8, J * 0.35, sunny);
    scat = ((uBetaR * dR * pR + uBetaM * dM * pM) * Ts * sunny * open + (uBetaR * dR + uBetaM * dM) * J) * max(ecl, vec3(0.003));
    if (uFlashCount + uBoltCount > 0) {
        // Lightning. (The clouds keep that of a bolt below them from most of the sky above.)
        float under = r < uCloudR + 1500.0 ? 1.0 : 1.0 - 0.85 * smoothstep(0.1, 0.7, cloudsAt(pbs / r, 2.0).r);
        vec3 drops = vec3(1.0e-5) * smoothstep(uCloudR + 800.0, uCloudR - 500.0, r);
        scat += flashScatter(transpose(uBodyRot) * ro, rdB, t - 0.5 * dt, t + 0.5 * dt, uBetaR * dR, uBetaM * dM + drops, ext * 0.8, under);
    }
    // Rain shafts below the cloud base: grey curtains, lit mostly by the sky
    // since the cloud above shades them.
    if (uHasClouds == 1 && uOpaqueDeck == 0 && uVolClouds == 0 && r < uCloudR && uDusty == 0.0) {
        vec3 pb = transpose(uBodyRot) * p;
        vec4 Wr = cloudsAt(pb / r, max(log2(t * pxRad() / (uAtmR * 0.00153)), 0.0));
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
    if (uDusty > 0.0 && uHasClouds == 1 && h < uDustH * 6.0) {
        // Dust storms: a tan pall that swallows the ground.
        float du = cloudsAt(pbs / r, max(log2(t * pxRad() / (uAtmR * 0.00153)), 0.0)).b;
        float churn = 0.65 + 0.7 * textureLod(uNoise3D, (pbs + uHighDrift + uChurn) / 21500.0, max(log2(t * pxRad() * 128.0 / 21500.0), 0.0)).r;
        float dext = uDusty * du * du * churn * exp(-h / uDustH);
        ext += vec3(dext);
        scat += dext * uDustCol * (Ts * open * (0.55 * phaseMie(cosT, 0.6) + 0.45 / (4.0 * PI)) * 1.6 + vec3(dot(J, vec3(0.3, 0.5, 0.2))) * 0.8) * max(ecl, vec3(0.003));
    }
}

#endif
