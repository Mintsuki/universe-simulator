// What stands between a point and its sun: the terrain (cascaded shadow maps),
// the clouds (their transmittance projected along the sunlight onto the cloud
// base) and other planets and moons (eclipses). All positions in the body frame.
#ifndef SHADOWS_GLSL
#define SHADOWS_GLSL

// ---- Terrain
uniform sampler2DArray uShadowMap; // depth from the sun, 0 nearest to it
uniform int uShadowCount;          // cascades in use, smallest first (0: none)
uniform mat3 uShadowRot[4];        // body frame to cascade axes (z towards the sun)
uniform vec3 uShadowOff[4];        // camera position in cascade axes (m)
uniform vec2 uShadowScale[4];      // half width, half depth (m)
uniform float uSunAngR;            // angular radius of the sun (rad): softens far shadows

const float SHADOW_SIZE = 2048.0;

float gShadowFoot = 0.0; // how wide a pixel is there (m), where known

// Lit fraction in one cascade at p (relative to the camera).
float shadowInCascade(int c, vec3 p, vec3 N, float ndl) {
    float R = uShadowScale[c].x, Z = uShadowScale[c].y;
    float texel = 2.0 * R / SHADOW_SIZE;
    vec3 q = uShadowRot[c] * (p + N * texel * 1.6) + uShadowOff[c];
    vec2 uv = q.xy / R * 0.5 + 0.5;
    float tanT = min(sqrt(max(1.0 - ndl * ndl, 0.0)) / max(ndl, 0.08), 8.0);
    float zr = 0.5 - 0.5 * q.z / Z - texel * (0.6 + 0.7 * tanT) * 0.5 / Z;
    float layer = float(c);
    if (gShadowFoot > texel) {
        // Seen from so far that a pixel holds several texels: their average will do.
        float w = min(gShadowFoot, 6.0 * texel) * 0.25 / (2.0 * R), lit = 0.0;
        for (int i = 0; i < 4; i++) lit += dot(vec4(greaterThanEqual(textureGather(uShadowMap, vec3(uv + (vec2(float(i & 1), float(i >> 1)) * 2.0 - 1.0) * w, layer)), vec4(zr))), vec4(1.0 / 16.0));
        return lit;
    }
    // How far away is what blocks the sun: that sets how soft the edge is.
    float sum = 0.0, n = 0.0;
    float sr = max(3.0 / SHADOW_SIZE, uSunAngR * 0.15);
    for (int i = 0; i < 4; i++) {
        vec2 o = vec2(float(i & 1), float(i >> 1)) * 2.0 - 1.0;
        vec4 z = textureGather(uShadowMap, vec3(uv + o * sr * 0.6, layer));
        vec4 b = vec4(lessThan(z, vec4(zr)));
        sum += dot(z, b);
        n += dot(b, vec4(1.0));
    }
    if (n < 0.5) return 1.0;
    // Well inside, if the place itself is in the dark too: from the bottom of a sunlit hollow
    // all the ground around is nearer to the sun.
    if (n > 15.5 && all(lessThan(textureGather(uShadowMap, vec3(uv, layer)), vec4(zr)))) return 0.0;
    float gap = max(zr - sum / n, 0.0) * 2.0 * Z;
    float pr = clamp(gap * uSunAngR / (2.0 * R), 0.75 / SHADOW_SIZE, 14.0 / SHADOW_SIZE);
    float lit = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            vec2 u = uv + vec2(float(x), float(y)) * pr;
            vec2 f = fract(u * SHADOW_SIZE - 0.5);
            vec4 s = vec4(greaterThanEqual(textureGather(uShadowMap, vec3(u, layer)), vec4(zr)));
            // (Gather order: (0,1) (1,1) (1,0) (0,0).)
            lit += mix(mix(s.w, s.z, f.x), mix(s.x, s.y, f.x), f.y);
        }
    return lit / 9.0;
}

float terrainShadow(vec3 p, vec3 N, float ndl) {
    for (int c = 0; c < uShadowCount; c++) {
        vec3 q = uShadowRot[c] * p + uShadowOff[c];
        float m = max(abs(q.x), abs(q.y)) / uShadowScale[c].x;
        if (m > 0.94) continue;
        float s = shadowInCascade(c, p, N, ndl);
        float w = smoothstep(0.82, 0.94, m);
        if (w > 0.0) s = mix(s, c + 1 < uShadowCount ? shadowInCascade(c + 1, p, N, ndl) : 1.0, w);
        return s;
    }
    return 1.0;
}

uniform int uAirShadow; // low sun: long shadows show in the haze

// One lookup in a wide cascade, for haze: is this point of the air in the
// shadow of the mountains?
float terrainShadowAir(vec3 p, float soft) {
    if (uShadowCount == 0 || uAirShadow == 0) return 1.0;
    int c = uShadowCount - 1;
    if (c > 0) {
        vec3 q1 = uShadowRot[c - 1] * p + uShadowOff[c - 1];
        if (max(abs(q1.x), abs(q1.y)) < uShadowScale[c - 1].x * 0.94) c--;
    }
    vec3 q = uShadowRot[c] * p + uShadowOff[c];
    float R = uShadowScale[c].x, Z = uShadowScale[c].y;
    float m = max(abs(q.x), abs(q.y)) / R;
    if (m > 0.98) return 1.0;
    // Averaged over a patch about soft metres across.
    float zr = 0.5 - 0.5 * q.z / Z - 4.0 * R / SHADOW_SIZE / Z, lit = 0.0;
    for (int i = 0; i < 5; i++) {
        vec2 o = i == 4 ? vec2(0.0) : vec2(i < 2 ? 0.5 : -0.5, (i & 1) == 0 ? 0.35 : -0.65) * (i < 2 ? 1.0 : -1.0);
        lit += step(zr, textureLod(uShadowMap, vec3((q.xy + o * soft) / R * 0.5 + 0.5, float(c)), 0.0).r) * 0.2;
    }
    return mix(lit, 1.0, smoothstep(0.85, 0.98, m));
}

// ---- Clouds
uniform sampler2DArray uCloudShadow; // transmittance towards the sun; near and far map
uniform int uCloudShadowOn;
uniform vec3 uCsN[2];                // map centres: direction ...
uniform vec3 uCsE1[2];               // ... and axes
uniform vec3 uCsE2[2];
uniform vec2 uCsExtent;              // half widths (m)

// A little wider than bilinear, so the texels of the map do not show.
float csSample(vec2 uv, float layer) {
    const float o = 0.8 / 512.0;
    return 0.25 * (textureLod(uCloudShadow, vec3(uv + vec2(o, o * 0.4), layer), 0.0).r +
                   textureLod(uCloudShadow, vec3(uv + vec2(-o * 0.4, o), layer), 0.0).r +
                   textureLod(uCloudShadow, vec3(uv + vec2(-o, -o * 0.4), layer), 0.0).r +
                   textureLod(uCloudShadow, vec3(uv + vec2(o * 0.4, -o), layer), 0.0).r);
}

// Direct sunlight getting through the clouds above pb (from the planet's
// centre), and in y how far the maps reach there (0: use the weather map).
vec2 cloudShadowTap(vec3 pb, vec3 sunB, float baseR, float thick, bool smoothTap) {
    if (uCloudShadowOn == 0) return vec2(1.0, 0.0);
    float r = length(pb);
    float b = dot(pb, sunB);
    float t = r < baseR ? -b + sqrt(max(b * b - (r * r - baseR * baseR), 0.0)) : 0.0;
    vec3 d = normalize(pb + sunB * t);
    for (int k = 0; k < 2; k++) {
        float dn = dot(d, uCsN[k]);
        if (dn < 0.5) continue;
        vec2 q = vec2(dot(d, uCsE1[k]), dot(d, uCsE2[k])) / dn * baseR / uCsExtent[k];
        float m = max(abs(q.x), abs(q.y));
        if (m > 0.98) continue;
        if (!smoothTap) // (haze: one lookup will do)
            return vec2(textureLod(uCloudShadow, vec3(q * 0.5 + 0.5, float(k)), 0.0).r, k == 0 ? 1.0 : 1.0 - smoothstep(0.8, 0.98, m));
        float s = csSample(q * 0.5 + 0.5, float(k));
        float w = 1.0;
        if (k == 0 && m > 0.85) {
            vec2 q1 = vec2(dot(d, uCsE1[1]), dot(d, uCsE2[1])) / max(dot(d, uCsN[1]), 0.1) * baseR / uCsExtent.y;
            s = mix(s, csSample(q1 * 0.5 + 0.5, 1.0), smoothstep(0.85, 0.98, m));
        } else if (k == 1) w = 1.0 - smoothstep(0.8, 0.98, m);
        // Up inside the cloud layer, less and less of it is overhead.
        if (r > baseR) {
            float middle = max(textureLod(uCloudShadow, vec3(q * 0.5 + 0.5, float(k)), 0.0).g * 1000.0, 150.0);
            s = mix(s, 1.0, smoothstep(0.0, 2.2 * middle, r - baseR));
        }
        return vec2(s, w);
    }
    return vec2(1.0, 0.0);
}

vec2 cloudShadow(vec3 pb, vec3 sunB, float baseR, float thick) { return cloudShadowTap(pb, sunB, baseR, thick, true); }

// ---- Eclipses
uniform int uOccCount;
uniform vec4 uOcc[4];     // centre (body frame, m) and radius of bodies near the line to the sun
uniform vec3 uOccGlow[4]; // red light their air bends into the umbra

// Sunlight left at p (from the planet's centre) with moons or planets before the sun.
vec3 eclipse(vec3 p, vec3 sunB) {
    vec3 lit = vec3(1.0);
    for (int i = 0; i < uOccCount; i++) {
        vec3 d = uOcc[i].xyz - p;
        float dist = length(d);
        float a = uOcc[i].w / dist, s = max(uSunAngR, 1e-6);
        // Angle between the centres, stable for small angles.
        float sep = length(cross(d / dist, sunB));
        if (dot(d, sunB) < 0.0 || sep > a + s) continue;
        float full = min(1.0, (a * a) / (s * s)); // an annular eclipse leaves a ring of sun
        float cover = full * smoothstep(a + s, abs(a - s), sep);
        lit *= vec3(1.0 - cover) + uOccGlow[i] * cover;
    }
    return lit;
}

#endif
