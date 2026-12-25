// Planet surface shading: biomes from climate, rock on slopes, snow and ice,
// water with Fresnel reflection and sun glint, lava glow, cloud shadows and
// sunlight attenuated by the atmosphere.
#include "common/common.glsl"
#include "planet/atmo_common.glsl"
#include "planet/shadows.glsl"

in vec3 vTex;
in vec3 vWorldRel;
in vec3 vBodyRel;
flat in float vLayer;
flat in float vLevel;
in float vSkirt;
out vec4 fragColor;

uniform sampler2DArray uPoolP;
uniform sampler2DArray uPoolW;
uniform sampler2DArray uPoolN;
uniform sampler2DArray uPoolM;
uniform sampler2DArray uPoolM2;
uniform sampler3D uNoise3D;
uniform samplerCube uClouds;
uniform samplerCube uCloudsNext; // the map after it, and how far now lies between them
uniform float uWeatherMix;
#include "planet/cloud_type.glsl"
vec4 cloudsAt(vec3 d, float lod) {
    vec4 W = textureLod(uClouds, d, lod);
    return uWeatherMix > 0.0 ? mix(W, textureLod(uCloudsNext, d, lod), uWeatherMix) : W;
}

uniform mat3 uBodyRot;
uniform vec3 uSunDirBody;
uniform float uSunIrr;
uniform vec3 uSunColor;
uniform vec3 uCamBody;
uniform vec3 uCamMod;
uniform int uType;
uniform int uLump;     // 1: far from round, so that the way out from its centre tells little of its slopes
uniform int uLiquid;
uniform int uLife;
uniform float uIceCap;
uniform float uVolcanism;
uniform float uTime;
uniform vec3 uRock;
uniform vec3 uRock2;
uniform vec3 uSand;
uniform vec3 uLiquidColor;
uniform vec3 uVeg;
uniform vec3 uIce;
uniform int uHasClouds;
uniform float uCloudR;
uniform float uCloudThick;
uniform samplerCube uElevCube; // ground level for the weather (cloud bases rise over highlands)
uniform int uFarShadows;       // 1: clouds_volume.frag adds the shadows of clouds beyond the reach of the maps
uniform float uLavaRadiance;
uniform int uDebug;
#include "planet/lightning.glsl"
uniform float uRain;       // rain or hail on the water around the camera, 0..1
uniform vec3 uRipE1, uRipE2; // axes of the water surface there
uniform float uDropScale;  // size of the rings (1: raindrops)
uniform float uHailCover;  // hailstones lying around the camera, 0..1

// Pixel footprint on the ground (m): picks the noise mip level, so detail fades
// into its average with distance instead of turning into static.
float gFoot = 0.0;

// Noise tiling every `period` metres (16 lattice cells).
float tn(vec3 p, float period) { return textureLod(uNoise3D, p / period, max(log2(gFoot * 128.0 / period), 0.0)).r; }

// Seamless detail noise around the camera: L metres per lattice cell. (L must be
// a power of two up to 64: the coordinates wrap every 1024 m.)
float dnoise(vec3 np, float L) { return textureLod(uNoise3D, np / (L * 16.0), max(log2(gFoot * 8.0 / L), 0.0)).r; }
vec3 dnoise3(vec3 np, float L) { return textureLod(uNoise3D, np / (L * 16.0), max(log2(gFoot * 8.0 / L), 0.0)).rgb; }

// Detail at every zoom level: noise octaves whose cells span about 3 to 50 pixels,
// fading in and out as the view scale changes, so ground never looks like flat
// paint, from orbit or from knee height. Four independent values around 0.
vec4 zoomNoise(vec3 np, vec3 pa) {
    float l = log2(max(gFoot, 0.01) * 48.0); // log2 of the period whose cells are 3 pixels wide
    float k0 = floor(l), f = l - k0;
    vec4 s = vec4(0.0);
    float w2 = 0.0;
    for (int i = 1; i <= 5; i++) {
        float k = k0 + float(i);
        float w = i == 1 ? 1.0 - f : (i == 5 ? f : 1.0);
        if (k < 1.0) continue; // finer than the noise can go near the camera
        float period = exp2(k);
        // (Fine octaves use the wrapped coordinates, for precision.)
        s += w * (textureLod(uNoise3D, (k <= 10.0 ? np : pa) / period + k * 0.37, max(log2(gFoot * 128.0 / period), 0.0)) - 0.5);
        w2 += w * w;
    }
    return s * 1.6 / sqrt(max(w2, 1.0));
}

// A web of cracks whose mesh also follows the zoom level: distance to the nearest
// crack, 0 on it, in units of the noise.
float zoomCracks(vec3 pa, float cellPx) {
    float l = log2(max(gFoot, 0.05) * cellPx * 16.0);
    float k0 = max(floor(l), 9.0), f = clamp(l - k0, 0.0, 1.0);
    float p0 = exp2(k0), p1 = p0 * 2.0;
    float a = abs(textureLod(uNoise3D, pa / p0 + k0 * 0.31, max(log2(gFoot * 128.0 / p0), 0.0)).b - 0.5);
    float b = abs(textureLod(uNoise3D, pa / p1 + (k0 + 1.0) * 0.31, max(log2(gFoot * 128.0 / p1), 0.0)).b - 0.5);
    return min(a + f * 0.12, b + (1.0 - f) * 0.12); // one mesh closes as the next opens
}

// Beds of rock on cliff faces: layers of uneven thickness, hardness and colour
// from noise along the height, streaked by water running down the face.
vec3 strataColor(float h, vec3 np, float coarse, float mid) {
    float bh = h + (coarse - 0.5) * 14.0 + (mid - 0.5) * 4.0;
    float thick = textureLod(uNoise3D, vec3(bh / 640.0, 0.13, 0.71), max(log2(gFoot * 128.0 / 640.0), 0.0)).r;  // ~40 m
    float beds = textureLod(uNoise3D, vec3(bh / 150.0, 0.57, 0.29), max(log2(gFoot * 128.0 / 150.0), 0.0)).g;   // ~9 m
    float thin = textureLod(uNoise3D, vec3(bh / 34.0, 0.83, 0.41), max(log2(gFoot * 128.0 / 34.0), 0.0)).b;     // ~2 m
    float hard = smoothstep(0.42, 0.58, beds * 0.65 + thick * 0.35);
    vec3 c = mix(uRock2, uRock, smoothstep(0.35, 0.65, thick));
    c = mix(c, mix(uSand, uRock, 0.35), hard * 0.45);
    c *= 0.74 + 0.36 * hard + (thin - 0.5) * 0.5;
    c *= 1.0 - 0.45 * smoothstep(0.64, 0.7, beds) * smoothstep(0.6, 0.4, thick); // the odd dark seam
    return c;
}

// Rings spreading from drops on water: slope of the surface at uv (m). Each cell of
// a grid takes a hit now and then; the ring runs out and dies away.
vec2 rainRings(vec2 uv, float rate) {
    vec2 g = vec2(0.0);
    for (int layer = 0; layer < 3; layer++) {
        float s = (layer == 0 ? 0.22 : layer == 1 ? 0.37 : 0.61) * uDropScale;
        vec2 p = uv / s + float(layer) * 7.31;
        vec2 id = floor(p), f = fract(p);
        float tt = uTime * (layer == 0 ? 2.1 : layer == 1 ? 1.5 : 1.1) + hash12(id + float(layer) * 13.7) * 9.0;
        float cyc = floor(tt), age = fract(tt);
        if (hash12(id * 1.31 + cyc * 0.619 + float(layer)) > rate) continue;
        vec2 c = 0.3 + 0.4 * vec2(hash12(id + cyc * 0.37), hash12(id.yx + cyc * 0.71 + 3.0));
        vec2 d = f - c;
        float r = length(d), R = age * 0.42;
        float w = 0.035 + 0.03 * age;
        float ring = sin((r - R) / w * 2.4) * exp(-pow((r - R) / (w * 1.6), 2.0)) * (1.0 - age) * (1.0 - age);
        g += d / max(r, 1e-3) * ring;
    }
    return g;
}

#include "planet/season.glsl"

// tS: temperature of the season; season: seasonAt() there.
vec3 landAlbedo(float temp, float tS, vec4 season, float moist, float extra, float crater, float wet, float sand, float slope, float h,
                float rough, vec3 np, float dist, vec3 up, vec3 pa, float steep, float volc, float cls, vec4 zn) {
    float n1 = 0.5, n2 = 0.5, n3 = 0.5;
    if (dist < 40000.0 || uType == 7 || uType == 8) n1 = dnoise(np, 64.0), n2 = dnoise(np, 16.0), n3 = dnoise(np, 4.0); // (farther off they are left out below)
    float fine = mix(0.5, n3, 1.0 - smoothstep(300.0, 1500.0, dist));
    float mid = mix(0.5, n2, 1.0 - smoothstep(1500.0, 8000.0, dist));
    float coarse = mix(0.5, n1, 1.0 - smoothstep(6000.0, 40000.0, dist));
    float var = (coarse - 0.5) * 0.4 + (mid - 0.5) * 0.3 + (fine - 0.5) * 0.25 + zn.r * 0.35;
    vec3 rock = mix(uRock2, uRock, clamp(0.5 + var * 1.5 + rough * 0.2, 0.0, 1.0));
    vec3 c = rock;
    if (uType == 3 || uType == 4) { // terrestrial / ocean
        float desert = smoothstep(0.38, 0.18, moist) * smoothstep(-2.0, 14.0, temp);
        vec3 soil = mix(uRock * 1.05 + vec3(0.04, 0.03, 0.0), uSand, desert);
        c = mix(rock, soil, 0.6);
        // Landscape patchiness at several scales (fields, woods, bare ground).
        float big = tn(pa, 70000.0);
        float med = mix(tn(pa + 27900.0, 9000.0), 0.5, smoothstep(1.5e5, 1.2e6, dist));
        float region = tn(pa, 1.6e6) - 0.5 + (tn(pa + 3.1e5, 3.7e5) - 0.5) * 0.8;
        float patchV = (big - 0.5) * 0.8 + region * 0.7 + (med - 0.5) * 0.6 + (coarse - 0.5) * 0.5 + (mid - 0.5) * 0.4 + zn.r * 0.4;
        c *= 0.85 + patchV * 0.4;
        if (uLife == 1) {
            float veg = smoothstep(0.2, 0.55, moist + wet * 0.3 + extra * 0.15 + patchV * 0.25) * smoothstep(-9.0, 6.0, temp);
            veg *= 1.0 - smoothstep(0.25, 0.5, slope);
            float forest = smoothstep(0.42, 0.68, moist + var * 0.3 + patchV * 0.6) * smoothstep(-2.0, 8.0, temp);
            float tropical = smoothstep(20.0, 28.0, temp) * smoothstep(0.55, 0.8, moist);
            float boreal = 1.0 - smoothstep(-2.0, 8.0, temp);
            vec3 grass = mix(uVeg * 1.6 + vec3(0.05, 0.04, 0.0), vec3(0.42, 0.38, 0.18), smoothstep(0.5, 0.25, moist) * 0.7);
            vec3 trees = mix(uVeg * 0.85, uVeg * vec3(0.6, 0.8, 0.75), boreal);
            trees = mix(trees, uVeg * vec3(0.8, 1.05, 0.7), tropical);
            // The seasons: woods that turn and shed their leaves between the evergreen
            // ones of the cold north and of the tropics; grass that bleaches in winter,
            // or in the dry season where it never gets cold.
            float leafy = (1.0 - boreal) * (1.0 - tropical);
            float autumn = smoothstep(13.0, 8.5, tS) * smoothstep(-2.0, 4.0, tS) * smoothstep(-0.04, -0.3, season.w);
            float bare = smoothstep(7.5, 2.0, tS) * (1.0 - autumn);
            vec3 turned = mix(uVeg * vec3(2.6, 1.35, 0.5), uVeg * vec3(2.2, 0.6, 0.45), clamp(0.5 + patchV * 1.2 + zn.g * 0.8, 0.0, 1.0));
            trees = mix(trees, turned, autumn * leafy * 0.85);
            trees = mix(trees, vec3(0.17, 0.145, 0.12), bare * leafy * 0.8);
            float fresh = smoothstep(0.12, 0.45, season.w) * smoothstep(4.0, 9.0, tS) * smoothstep(19.0, 13.0, tS);
            grass = mix(grass, grass * vec3(0.92, 1.25, 0.8), fresh);
            float parched = smoothstep(-0.6, -4.0, season.x) * smoothstep(17.0, 21.0, temp) * smoothstep(0.85, 0.5, moist);
            grass = mix(grass, vec3(0.36, 0.31, 0.17), max(smoothstep(8.0, 0.0, tS) * 0.75, parched * 0.65));
            vec3 vc = mix(grass, trees, forest);
            vc *= 0.8 + var * 0.6 + patchV * 0.3;
            vec3 tundra = mix(uRock * 0.9, vec3(0.35, 0.33, 0.25), 0.5);
            vc = mix(vc, tundra, smoothstep(2.0, -6.0, temp));
            c = mix(c, vc, veg);
        }
        // Beaches near sea level.
        // (Not on the marshy plains of deltas, which lie just as low.)
        if (uLiquid == 1)
            c = mix(c, uSand * (0.95 + var * 0.3), (1.0 - smoothstep(1.0, 4.0 + var * 4.0, h)) * (1.0 - smoothstep(0.1, 0.25, slope)) *
                                                   (1.0 - smoothstep(0.0, 0.3, -cls)) * (1.0 - wet));
    } else if (uType == 5) { // desert
        c = mix(rock, uSand * (0.9 + var * 0.4), clamp(sand + 0.25 - slope, 0.0, 1.0));
        c *= 0.9 + crater * 0.15;
    } else if (uType == 6) { // ice
        float lines = extra;
        c = mix(uIce * (0.92 + var * 0.15), uRock, clamp(lines * 0.8 + (var - 0.2) * 0.4, 0.0, 0.85));
        c = mix(c, uRock2, crater * 0.3);
    } else if (uType == 7) { // barren
        // Regolith is an even grey; with the sun high, craters show by brightness alone,
        // and patchy rock would drown them out.
        c = mix(mix(uRock2, uRock, clamp(0.78 + var * 0.5, 0.0, 1.0)), uRock2 * (0.95 + var * 0.15), extra);
        // Old lava plains: broad darker patches with ragged shores.
        float maria = tn(pa, uAtmR * 6.0) + (tn(pa + 1.0e5, uAtmR * 1.5) - 0.5) * 0.4 + (tn(pa, uAtmR * 0.3) - 0.5) * 0.15;
        c *= mix(1.0, 0.5, smoothstep(0.5, 0.56, maria) * (1.0 - 0.5 * rough));
        // Regolith is dark; fresh ejecta around craters is not.
        // (Thrown out in uneven splashes.)
        c *= 0.58 * (1.0 + var * 0.35) * (1.0 + 1.2 * crater * clamp(0.75 + zn.g * 0.9 + (n1 - 0.5) * 1.2, 0.0, 1.4));
        if (uIceCap > 0.0) {
            // A comet: clean ice where the crust has broken away, in hollows and at cliffs.
            float bare = tn(pa + 3.0e4, uAtmR * 1.3) * 0.6 + tn(pa, uAtmR * 0.22) * 0.4 + zn.b * 0.1;
            c = mix(c, vec3(0.34, 0.37, 0.41), smoothstep(0.66 - 0.05 * uIceCap, 0.72, bare) * 0.8);
        }
    } else if (uType == 8) { // volcanic
        float sulf = smoothstep(0.35, 0.65, n1 * 0.6 + tn(pa, 90000.0) * 0.6);
        c = mix(uRock, uRock2, sulf * 0.7);
        c = mix(c, uSand, smoothstep(0.6, 0.8, tn(pa + 90000.0, 30000.0)) * 0.6);
        c = mix(c, vec3(0.05, 0.04, 0.035), smoothstep(0.3, 0.6, extra));
    } else if (uType == 9) { // lava world crust
        c = rock * (0.26 + var * 0.2); // fresh basalt
    } else if (uType == 10) { // greenhouse
        c = mix(rock, uRock2, smoothstep(0.3, 0.7, extra + var));
    } else if (uType == 11) { // titan
        c = mix(rock, uSand, clamp(sand * 1.2 + var * 0.3, 0.0, 1.0));
    }
    // Salt crust and pale sediment (salt pans, the shores of brine lakes, dry
    // washes), and marsh.
    if (cls > 0.05) {
        float k = smoothstep(0.08, 0.9, cls);
        vec3 pale = mix(uSand, vec3(0.78, 0.74, 0.66), 0.5) * (0.92 + var * 0.3);
        // Salt polygons: a net of low ridges, close up.
        float ridges = (1.0 - smoothstep(0.012, 0.04, abs(dnoise(np, 8.0) - 0.5))) * (1.0 - smoothstep(200.0, 1500.0, dist));
        vec3 crust = vec3(0.93, 0.93, 0.92) * (0.96 + var * 0.1) * (1.0 - 0.15 * ridges);
        c = mix(c, mix(pale, crust, smoothstep(0.5, 0.9, cls)), k);
    } else if (cls < -0.05) {
        float k = smoothstep(0.08, 0.7, -cls);
        // Reeds and sedge in tussocks, or bare mud on lifeless worlds.
        vec3 reeds = mix(uVeg * vec3(1.05, 1.3, 0.75) + vec3(0.02, 0.035, 0.0), uVeg * vec3(0.7, 0.75, 0.45), 0.4 + 0.8 * (mid - 0.5));
        reeds *= 0.85 + 0.5 * (fine - 0.5) + 0.3 * (coarse - 0.5);
        if (uLife != 1) reeds = vec3(0.12, 0.11, 0.08) * (0.9 + var * 0.3);
        c = mix(c, reeds, k * 0.9);
    }
    // Rock shows through on steep slopes.
    float rockAmt = smoothstep(0.3, 0.55, slope);
    c = mix(c, rock, rockAmt);
    // Layered strata on cliffs, mesas and terrace risers: bands on absolute
    // height, gently warped, faded out before they would alias.
    float bandFade = 1.0 - smoothstep(8000.0, 40000.0, dist);
    float strataW = rockAmt * clamp(steep * 1.6, 0.0, 1.0) * bandFade; // escarpments and terraces only
    if (strataW > 0.0) c = mix(c, strataColor(h, np, coarse, mid) * (1.0 + zn.g * 0.35), strataW);
    // Volcanic cones: dark basalt and ash towards the summit.
    if (volc > 0.0) {
        vec3 basalt = vec3(0.075, 0.07, 0.065) * (0.85 + var * 0.6);
        c = mix(c, basalt, smoothstep(0.45, 0.85, volc) * (uType == 3 || uType == 4 ? 0.75 : 0.9));
    }
    // Snow and ice caps.
    float snowLine = -2.0 + var * 6.0 - uIceCap * 25.0;
    if (uType == 5) snowLine = -70.0 + uIceCap * 40.0 + var * 10.0;
    // (Only where it can snow: not on airless rock or in methane weather.)
    if (uType == 3 || uType == 4 || uType == 5) {
        float snow = smoothstep(snowLine + 1.0, snowLine - 3.0, tS) * (1.0 - smoothstep(0.45, 0.75, slope));
        c = mix(c, uIce * (0.95 + var * 0.1), snow);
    }
    // Everyday unevenness, a little in hue as well.
    float uneven = uType == 7 ? 0.3 : 1.0; // (craters, not colour, make the face of airless rock)
    c *= 1.0 + (zn.r * 0.3 + zn.b * 0.12) * uneven;
    return max(c * (1.0 + zn.a * vec3(0.08, 0.0, -0.08)), vec3(0.0));
}

// Ground that the clouds hid entirely in the last picture, here and for some way around, needs
// no colour: they still do.
uniform int uHidden;            // there is such a picture (1)
uniform sampler2D uCloudBefore; // a: how much shows through
uniform sampler2D uCloudBeforeInfo; // r: how far it was (km)
uniform mat4 uBeforeProj;       // from a direction now (world) to the screen then
bool hiddenByCloud() {
    if (uHidden == 0) return false;
    vec4 q = uBeforeProj * vec4(normalize(vWorldRel), 0.0);
    if (q.w <= 0.0) return false;
    vec2 uv = q.xy / q.w * 0.5 + 0.5, m = 14.0 * uViewport.zw;
    if (any(lessThan(uv, m)) || any(greaterThan(uv, 1.0 - m))) return false;
    float most = textureLod(uCloudBefore, uv, 0.0).a, far = textureLod(uCloudBeforeInfo, uv, 0.0).r;
    for (int i = 0; i < 8 && most < 0.002; i++) {
        float a = float(i) * 0.785398;
        vec2 u = uv + vec2(cos(a), sin(a)) * m * (0.5 + 0.5 * float(i & 1));
        most = max(most, textureLod(uCloudBefore, u, 0.0).a);
        far = max(far, textureLod(uCloudBeforeInfo, u, 0.0).r);
    }
    // (A summit coming into view in front of the cloud is not hidden by it.)
    return most < 0.002 && far * 1000.0 < length(vWorldRel) * 0.85;
}

void main() {
    vec3 dpx = dFdx(vBodyRel), dpy = dFdy(vBodyRel);
    if (uDebug == 0 && hiddenByCloud()) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    gFoot = sqrt(length(dpx) * length(dpy)); // between the long and short axes at grazing angles
    vec3 uvl = vTex;
    vec4 P = texture(uPoolP, uvl);
    float h = P.w;
    vec2 wc = texture(uPoolW, uvl).rg;
    float water = wc.x, cls = wc.y;
    vec4 nr = texture(uPoolN, uvl);
    vec4 M = texture(uPoolM, uvl);
    vec4 M2 = texture(uPoolM2, uvl);
    float temp = M.x * 160.0 - 80.0;
    float moist = M.y, extra = M.z, crater = M.w;
    float wet = M2.x, sand = M2.y, steep = M2.z, volc = M2.w;
    float rough = nr.w * 0.5 + 0.5;

    vec3 posAbs = uCamBody + vBodyRel;
    float r = length(posAbs);
    vec3 up = posAbs / r;
    vec3 N = normalize(nr.xyz);
    vec3 Ng = N; // the lie of the land, without bumps
    float dist = length(vBodyRel);
    vec3 V = -vBodyRel / max(dist, 1e-6);
    vec3 L = uSunDirBody;
    vec3 np = uCamMod + vBodyRel;

    float depth = water - h;
    bool isWater = depth > 0.0 && uLiquid != 0 && vSkirt < 0.5;
    // Now, as against the yearly mean. (Lakes follow the seasons sooner than the
    // sea, the land soonest.)
    vec4 season = seasonAt(asin(clamp(up.z, -1.0, 1.0)));
    float tS = temp + (isWater ? (water > 1.0 ? season.z : season.y) : season.x * 0.9);
    float riverFoam = 0.0;

    // Material decisions use the geometric slope; bumps only affect lighting.
    float geoSlope = 1.0 - clamp(dot(N, up), 0.0, 1.0);
    // Bump detail finer than the mesh, at every zoom level.
    vec4 zn = isWater && uLiquid != 3 ? vec4(0.0) : zoomNoise(np, posAbs);
    if (!isWater) {
        float smoothGround = max(smoothstep(0.3, 0.9, cls), sand * 0.6); // salt pans, dunes
        // (The larger the scale, the gentler the slopes.)
        vec3 b = zn.gba * (0.25 + 0.45 * rough) * (1.0 - 0.8 * smoothGround) * pow(max(gFoot / 0.3, 1.0), -0.27);
        N = normalize(N + b - up * dot(b, up));
    }
    float slope = uLump == 1 ? geoSlope * 0.35 : geoSlope;

    float muSun = dot(uLump == 1 ? Ng : up, L);
    vec3 sunT = uHasAtm == 1 ? transmittanceToTop(max(r, uAtmR), muSun) : vec3(smoothstep(-0.02, 0.02, muSun));
    float shadow = 1.0;
    float rainWet = 0.0;
    float overcast = 0.0;
    if (uHasClouds == 1 && muSun > -0.1) {
        float cloudR = uCloudR + max(textureLod(uElevCube, up, 0.0).r + 700.0 - (uCloudR - uAtmR), 0.0);
        float tc = (cloudR - r) / max(muSun, 0.08);
        vec3 cp = posAbs + L * max(tc, 0.0);
        // Explicit level: derivatives are unreliable in this branch. Pixel
        // footprint over the weather map's texel (pi/2 R / 1024).
        // Near the camera, the shadows of the very clouds in the sky; farther off those of their pattern.
        vec2 cs = cloudShadow(posAbs, L, cloudR, uCloudThick);
        if (cs.y < 1.0) {
            vec4 Wc = cloudsAt(normalize(cp), max(log2(dist * pxRad() / (uAtmR * 0.00153)), 0.0));
            float hides = cloudHides(Wc), px = dist * pxRad();
            if (uFarShadows == 1) hides *= smoothstep(1500.0, 3000.0, px);
            shadow = 1.0 - 0.85 * hides;
        }
        shadow = mix(shadow, 0.08 + 0.92 * cs.x, cs.y);
        // Ground wet from the rain falling on it now.
        vec4 wx = cloudsAt(up, max(log2(dist * pxRad() / (uAtmR * 0.00153)), 0.0));
        rainWet = uType == 5 ? 0.0 : smoothstep(0.05, 0.4, wx.b); // (deserts: that is dust)
        overcast = smoothstep(0.45, 0.95, wx.r);
    }
    // Mountains between here and the sun, and moons.
    if (muSun > -0.05 && uShadowCount > 0) {
        float ndg = isWater ? muSun : dot(Ng, L);
        gShadowFoot = gFoot;
        shadow *= ndg > 0.0 ? terrainShadow(vBodyRel, isWater ? up : Ng, ndg) : 0.0;
    }
    vec3 ecl = eclipse(posAbs, L);
    vec3 E = uSunIrr * uSunColor * sunT * shadow * ecl;
    vec3 amb = uSunIrr * uSunColor * max(ecl, vec3(0.004)) * mix(skyAmbient(r, muSun), overcastAmbient(r, muSun) * 0.8, overcast);

    vec3 color;
    vec3 emissive = vec3(0.0);
    if (isWater) {
        vec3 Nw = up;
        float wf = 1.0 - smoothstep(500.0, 20000.0, dist);
        // Rivers flow down their water surface (lakes and the sea are level): the
        // gradient of the water level across neighbouring texels that are also
        // under water (the drop at the banks is not a slope of the river).
        vec3 flow = vec3(0.0);
        float slope = 0.0;
        if (wf > 0.0 && uLiquid != 3) {
            const float tx = 1.0 / 65.0;
            vec3 dPu = vec3(0.0), dPv = vec3(0.0);
            vec2 du = vec2(0.0), dv = vec2(0.0); // level change per side (backward, forward)
            vec2 nu = vec2(0.0), nv = vec2(0.0); // which sides are under water
            for (int k = 0; k < 2; k++) {
                float sgn = float(k * 2 - 1);
                vec3 tu = uvl + vec3(sgn * tx, 0.0, 0.0), tv = uvl + vec3(0.0, sgn * tx, 0.0);
                vec4 Pu = texture(uPoolP, tu), Pv = texture(uPoolP, tv);
                float Wu = texture(uPoolW, tu).r, Wv = texture(uPoolW, tv).r;
                if (Wu > Pu.w) { du[k] = sgn * (Wu - water); nu[k] = 1.0; dPu += sgn * (Pu.xyz - P.xyz); }
                if (Wv > Pv.w) { dv[k] = sgn * (Wv - water); nv[k] = 1.0; dPv += sgn * (Pv.xyz - P.xyz); }
            }
            // A river slopes on both sides of the pixel. A step on one side only is
            // where two water bodies meet, not a rapid: take the smaller slope.
            float wu = nu.x * nu.y > 0.5 ? (du.x * du.y > 0.0 ? 2.0 * sign(du.x) * min(abs(du.x), abs(du.y)) : 0.0) : du.x + du.y;
            float wv = nv.x * nv.y > 0.5 ? (dv.x * dv.y > 0.0 ? 2.0 * sign(dv.x) * min(abs(dv.x), abs(dv.y)) : 0.0) : dv.x + dv.y;
            vec3 g = vec3(0.0);
            if (dot(dPu, dPu) > 1e-6) g += dPu * (wu / dot(dPu, dPu));
            if (dot(dPv, dPv) > 1e-6) g += dPv * (wv / dot(dPv, dPv));
            g -= up * dot(g, up);
            slope = length(g);
            if (slope > 2e-5) flow = -g / slope;
        }
        if (wf > 0.0) {
            vec3 w;
            if (slope > 2e-5) {
                // Ripples carried downstream (two staggered phases, so the pattern
                // never stretches), faster on steeper reaches.
                // Manning: v = depth^(2/3) sqrt(slope) / n, n ~ 0.035 for natural channels.
                float speed = clamp(pow(clamp(depth, 0.3, 40.0), 0.667) * sqrt(slope) / 0.035, 0.1, 8.0);
                const float T = 2.5;
                float ph0 = fract(uTime / T), ph1 = fract(uTime / T + 0.5);
                float bw = 1.0 - abs(ph0 * 2.0 - 1.0);
                vec3 o0 = flow * speed * T * ph0, o1 = flow * speed * T * ph1;
                vec3 w0 = (dnoise3(np - o0, 4.0) - 0.5) * 0.7 + (dnoise3(np - o0 * 1.3, 1.0) - 0.5) * 0.3;
                vec3 w1 = (dnoise3(np - o1 + 7.3, 4.0) - 0.5) * 0.7 + (dnoise3(np - o1 * 1.3 + 7.3, 1.0) - 0.5) * 0.3;
                w = mix(w1, w0, bw);
                // Foam streaks along the current, white water on rapids.
                float f0 = dnoise(np - o0 * 1.1, 2.0), f1 = dnoise(np - o1 * 1.1 + 3.1, 2.0);
                float streak = mix(f1, f0, bw);
                float rapids = smoothstep(0.004, 0.03, slope);
                riverFoam = smoothstep(0.62 - 0.25 * rapids, 0.9, streak) * (0.25 + 0.75 * rapids) * wf;
            } else {
                vec3 wp = np + vec3(uTime * 0.7, uTime * 0.4, 0.0);
                w = (dnoise3(wp, 16.0) - 0.5) * 0.6 + (dnoise3(np - vec3(0.0, uTime * 0.9, uTime * 0.3), 4.0) - 0.5) * 0.4;
            }
            Nw = normalize(up + (w - up * dot(w, up)) * 0.25 * wf * (1.0 + 2.0 * riverFoam));
        }
        // Rain pocks the water: rings close by, a matt grey sheen farther off.
        float pocked = uLiquid == 3 ? 0.0 : max(rainWet * step(0.0, tS), 0.0);
        if (uRain > 0.0 && uLiquid != 3 && dist < 70.0) {
            vec2 g = rainRings(vec2(dot(np, uRipE1), dot(np, uRipE2)), 0.25 + 0.7 * uRain) * (1.0 - smoothstep(25.0, 70.0, dist)) * min(uRain * 2.0, 1.0);
            Nw = normalize(Nw + (uRipE1 * g.x + uRipE2 * g.y) * 0.55);
        }
        float cosV = max(dot(Nw, V), 0.0);
        float fres = 0.02 + 0.98 * pow(1.0 - cosV, 5.0);
        vec3 deep = uLiquidColor;
        vec3 shallow = uLiquid == 1 ? mix(uLiquidColor, vec3(0.1, 0.35, 0.38), 0.6) : uLiquidColor * 1.6;
        vec3 base = mix(shallow, deep, 1.0 - exp(-depth / 18.0));
        if (uLiquid == 1 && cls > 0.3) {
            // Brine: milky turquoise, the white salt bed showing through the shallows.
            vec3 brine = mix(vec3(0.55, 0.72, 0.68), vec3(0.16, 0.42, 0.45), 1.0 - exp(-depth / 6.0));
            base = mix(base, brine, smoothstep(0.3, 0.8, cls));
        } else if (uLiquid == 1 && cls < -0.3) {
            base = mix(base, vec3(0.05, 0.05, 0.025), smoothstep(0.3, 0.8, -cls) * 0.7); // tea-coloured marsh pools
        }
        // Sea ice: bays and tongues along its edge, then broken floes. (The temperature alone would draw
        // it with compasses.)
        float tIce = tS;
        if ((uLiquid == 1 || uLiquid == 2) && abs(tS + 2.5) < 7.0) {
            float drift = (tn(posAbs, 9.0e5) - 0.5) * 7.0 + (tn(posAbs + 3.0e4, 2.3e5) - 0.5) * 5.0 + (tn(posAbs, 5.0e4) - 0.5) * 2.0 + (tn(posAbs, 9.0e3) - 0.5) * 0.8;
            tIce += drift * smoothstep(7.0, 3.5, abs(tS + 2.5));
        }
        float ice = (uLiquid == 1 || uLiquid == 2) ? smoothstep(-1.4, -3.6, tIce) : 0.0;
        if (uLiquid == 3) {
            // Molten rock: rafts of dark crust, glowing in the gaps between them and
            // where the convection below keeps the surface open.
            float cd = zoomCracks(posAbs + uTime * 0.5, 40.0) + abs(zn.g) * 0.02;
            float heat = tn(posAbs + uTime * 3.0, 90000.0) * 0.55 + tn(posAbs, 1.1e6) * 0.45 + zn.r * 0.12; // 0..1, ~0.5
            float open = smoothstep(0.52, 0.66, heat);
            float gap = 0.02 + 0.07 * smoothstep(0.35, 0.65, heat);
            float glow = max(open * 0.75, 1.0 - smoothstep(gap * 0.3, gap, cd));
            glow = max(glow, 0.12 * exp(-cd * 18.0));
            // Deep red where it cools, orange to yellow where it is hottest.
            vec3 hot = mix(vec3(1.0, 0.13, 0.01), vec3(1.0, 0.5, 0.12), smoothstep(0.3, 1.0, glow));
            emissive = hot * glow * glow * uLavaRadiance;
            float crust = 1.0 - glow;
            base = vec3(0.045, 0.04, 0.038) * (1.0 + zn.b * 1.2) * (0.4 + 0.6 * crust);
            fres *= 0.3;
        }
        float ndl = max(dot(Nw, L), 0.0);
        vec3 diffuse = base / PI * E * ndl + base * amb;
        vec3 Rr = reflect(-V, Nw);
        // Unresolved waves widen the glint with distance (normalised Phong lobe).
        // (As wide as the slopes of the waves of a moderate wind make it, in streaks and patches where it blows more or
        // less: seen from space it is no ball but a wide, silvery field.)
        float shin = 800.0;
        if (dist > 2e3 && dot(Rr, L) > 0.6) {
            float calm = tn(posAbs * vec3(1.0, 1.0, 2.0), 9.0e5) * 0.4 + tn(posAbs.yzx * vec3(1.0, 2.0, 1.0) + 3.0e4, 2.3e5) * 0.35 + tn(posAbs, 6.0e4) * 0.25 - 0.5;
            shin = exp(mix(log(800.0), log(15.0) + clamp(calm * 9.0, -1.0, 1.5), smoothstep(log(2e3), log(2.5e5), log(dist))));
        }
        shin = mix(shin, 25.0, pocked * 0.8);
        fres = mix(fres, min(fres, 0.45) * 0.85 + 0.02, pocked * smoothstep(20.0, 150.0, dist)); // rough water mirrors less
        float spec = pow(max(dot(Rr, L), 0.0), shin) * (shin + 2.0) / (2.0 * PI) * 0.6;
        // Mirrored sky: paler and brighter low down, plain grey under cloud.
        float low = pow(1.0 - clamp(dot(Rr, up), 0.0, 1.0), 3.0);
        vec3 sky = amb * mix(mix(1.1, 2.6, low), 1.4, overcast);
        sky = mix(sky, vec3(dot(sky, vec3(0.3, 0.5, 0.2))), low * 0.5 * float(uLiquid == 1));
        color = diffuse * (1.0 - fres) + (sky * fres + E * spec * fres * step(0.0, muSun));
        if (uFlashCount + uBoltCount > 0) {
            float glint, flash = flashOn(posAbs, Nw, up, Rr, min(shin, 200.0), glint);
            color += uFlashCol * (flash * mix(base, vec3(0.85), riverFoam) / PI + glint * fres);
        }
        if (riverFoam > 0.0) // foam scatters light like snow
            color = mix(color, vec3(0.85) / PI * E * max(dot(up, L), 0.0) + vec3(0.85) * amb, riverFoam);
        if (ice > 0.0) {
            vec3 iceC = uIce * (0.85 + 0.15 * dnoise(np, 64.0));
            color = mix(color, iceC / PI * E * max(dot(up, L), 0.0) + iceC * amb, ice);
        }
    } else {
        vec3 alb = landAlbedo(temp, tS, season, moist, extra, crater, wet, sand, slope, h, rough, np, dist, up, posAbs, steep, volc, cls, zn);
        // Wet soil near rivers, and anything rained on, is darker.
        alb *= (1.0 - 0.25 * wet * float(uLiquid == 1)) * (1.0 - 0.35 * rainWet);
        if (rainWet > 0.0 && tS < 1.5 && uType != 11) {
            // Fresh snow: settles first in hollows and on the level.
            float fresh = smoothstep(1.5, -1.5, tS) * smoothstep(0.15, 0.75, rainWet + (dnoise(np, 4.0) - 0.5) * 0.5 + (dnoise(np, 32.0) - 0.5) * 0.4) * (1.0 - smoothstep(0.25, 0.6, slope));
            alb = mix(alb, uIce * 0.95, fresh * 0.92);
        }
        if (uHailCover > 0.0 && dist < 3000.0) {
            // Drifts and scatterings of hailstones.
            float hs = dnoise(np, 0.0625) * 0.6 + dnoise(np, 1.0) * 0.4;
            float lie = smoothstep(0.8 - 0.35 * uHailCover, 0.9 - 0.35 * uHailCover, hs) * (1.0 - smoothstep(0.3, 0.6, slope));
            alb = mix(alb, vec3(0.82, 0.85, 0.88), lie * min(uHailCover * 1.6, 1.0) * (1.0 - smoothstep(800.0, 3000.0, dist)) * 0.85);
        }
        float ndl = max(dot(N, L), 0.0) * smoothstep(-0.05, 0.05, muSun);
        vec3 flash = vec3(0.0);
        if (uFlashCount + uBoltCount > 0) {
            float wetGlint;
            flash = uFlashCol * flashOn(posAbs, N, up, reflect(-V, N), 30.0, wetGlint);
            flash += uFlashCol * wetGlint * 0.05 * rainWet;
        }
        // Sky light comes from above; slopes facing away from it get what the ground
        // around them bounces back.
        float upN = dot(N, up);
        vec3 ambN = amb * (0.5 + 0.5 * upN) + alb * E * max(muSun, 0.0) / PI * (0.5 - 0.5 * upN) * 0.6;
        color = alb / PI * (E * ndl + flash) + alb * ambN;
        if (uType == 8 || uType == 9) {
            // Glowing volcanic vents and lava flows.
            float vent = uType == 8 ? smoothstep(0.55, 0.9, extra) * smoothstep(0.55, 0.75, tn(posAbs, 15000.0)) : 0.0;
            float cracks = 0.0;
            if (uType == 9) {
                // Fissures: a thin hot core in a wider dull glow, only in active regions.
                float cd = zoomCracks(posAbs + 42000.0, 60.0) + abs(zn.g) * 0.015;
                float alight = smoothstep(0.38, 0.55, tn(posAbs + 9.0e4, 6.0e5) * 0.6 + tn(posAbs, 5.0e4) * 0.4);
                cracks = (smoothstep(0.014, 0.003, cd) + 0.1 * exp(-cd * 40.0)) * alight;
            }
            float g = vent + cracks;
            emissive = mix(vec3(1.0, 0.14, 0.01), vec3(1.0, 0.45, 0.1), smoothstep(0.2, 1.0, g)) * g * uLavaRadiance * uVolcanism;
        }
    }
    color += emissive;
    if (uDebug != 0) {
        // Diagnostic views, displayed as if lit at a fixed brightness.
        vec3 dc = vec3(0.0);
        if (uDebug == 1) dc = mix(vec3(0.6, 0.3, 0.1), vec3(0.1, 0.4, 1.0), moist);
        else if (uDebug == 2) dc = mix(vec3(0.1, 0.2, 1.0), vec3(1.0, 0.2, 0.05), clamp((temp + 30.0) / 70.0, 0.0, 1.0));
        else if (uDebug == 3) dc = isWater ? vec3(0.0, 0.1, 0.4) : landAlbedo(temp, tS, season, moist, extra, crater, wet, sand, slope, h, rough, np, dist, up, posAbs, steep, volc, cls, zn);
        else if (uDebug == 4) dc = N * 0.5 + 0.5;
        else if (uDebug == 5) dc = isWater ? vec3(0.0, 0.0, 0.3) : vec3(fract(h / 500.0), clamp(h / 5000.0, 0.0, 1.0), wet);
        else if (uDebug == 6) {
            float l = vLevel;
            dc = 0.5 + 0.5 * cos(6.2831 * (l / 7.0 + vec3(0.0, 0.33, 0.67)));
            vec2 g = fract(vTex.xy * 65.0);
            if (min(g.x, g.y) < 0.06) dc *= 0.6;
            if (vTex.x < 0.01 || vTex.y < 0.01 || vTex.x > 0.99 || vTex.y > 0.99) dc = vec3(0.0);
        }
        fragColor = vec4(dc * 0.5 / max(exposure(), 1e-30) * exposure(), 1.0);
        fragColor.rgb = dc * 0.6;
        return;
    }
    fragColor = vec4(min(color * exposure(), vec3(2e4)), 1.0);
}
