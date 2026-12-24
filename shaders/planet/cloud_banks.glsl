// How the main clouds are spread, between the weather map (hundreds of km) and the single cloud. The same
// for the volume (cloud_shape.glsl) and the sheet that stands for it from afar (cloud_far.glsl). Needs
// uCloudNoise.
#ifndef CLOUD_BANKS_GLSL
#define CLOUD_BANKS_GLSL

// The patterns the clouds are made of repeat every 16 and 43 km. Close by nobody can tell, but from
// orbit a wide field would look knitted, in stripes. So every region some tens of km across takes them
// from another place, and they are pulled out of line on top of that.
vec3 gWarp = vec3(0.0);          // add to a place before looking it up in the patterns
vec3 gPlaceA = vec3(0.0), gPlaceB = vec3(0.0); // where this region takes them from, and the next one
vec2 gPlaceW = vec2(1.0, 0.0);   // how much of each

vec4 patterned(vec3 p, float period, vec3 at, float lod) {
    vec4 a = textureLod(uCloudNoise, (p + gPlaceA) / period + at, lod);
    if (gPlaceW.y < 0.02) return a;
    vec4 b = textureLod(uCloudNoise, (p + gPlaceB) / period + at, lod);
    // (Weighted so that the ups and downs stay as great as in either.)
    return 0.5 + (a - 0.5) * gPlaceW.x + (b - 0.5) * gPlaceW.y;
}

// Two patterns, of full size and of half, sm of the second (see smallHeaps()).
vec4 sized(vec3 p, float period, vec3 at, float texel, float foot, float sm) {
    float w = smoothstep(0.35, 0.65, sm);
    vec4 a = vec4(0.5), b = vec4(0.5);
    if (w < 0.99) a = patterned(p, period, at, max(log2(foot / texel), 0.0));
    if (w < 0.01) return a;
    b = patterned(p, period * 0.5, at, max(log2(foot / (texel * 0.5)), 0.0));
    if (w > 0.99) return b;
    return 0.5 + ((a - 0.5) * (1.0 - w) + (b - 0.5) * w) / sqrt(w * w + (1.0 - w) * (1.0 - w));
}

vec3 placeOf(float i) { return fract(sin(vec3(i * 12.9898 + 1.7, i * 78.233 + 4.1, i * 37.719 + 9.2)) * 4375.5453) * 688000.0; }

// A pattern taken from other places in other regions, which v (level lines of some noise) tells apart.
vec4 regional(vec3 p, float period, float at, float lod, float v) {
    float i = floor(v), m = smoothstep(0.2, 0.8, v - i);
    vec4 a = textureLod(uCloudNoise, (p + placeOf(i + 31.0)) / period + at, lod);
    if (m < 0.02) return a;
    vec4 b = textureLod(uCloudNoise, (p + placeOf(i + 32.0)) / period + at, lod);
    return 0.5 + ((a - 0.5) * (1.0 - m) + (b - 0.5) * m) / sqrt(m * m + (1.0 - m) * (1.0 - m));
}

// place: on the base sphere (body frame, m); drift: how far the wind has carried the clouds; W: their weather.
void cloudBanks(vec3 place, vec3 drift, float foot, inout vec4 W) {
    vec3 p = place + drift;
    // (Smooth: anything steeper would draw single clouds out into slivers.)
    vec4 s = textureLod(uCloudNoise, p / 688000.0, max(log2(foot / 5375.0), 2.7));
    gWarp = (s.rgb - 0.5) * 34000.0;
    float v = textureLod(uCloudNoise, p / 688000.0 + vec3(0.21, 0.57, 0.83), max(log2(foot / 5375.0), 2.2)).r * 3.5, i = floor(v), m = smoothstep(0.25, 0.75, v - i);
    gPlaceA = placeOf(i);
    gPlaceB = placeOf(i + 1.0);
    gPlaceW = vec2(1.0 - m, m) / sqrt(m * m + (1.0 - m) * (1.0 - m));
    // Clouds are not strewn evenly. They gather in masses of every size, from some 170 km down to a few,
    // with clear air between them. (Decks are of one piece; what holes they have are small.)
    float broken = smoothstep(0.0, 0.25, W.r) * smoothstep(1.0, 0.7, W.r);
    if (broken <= 0.0) return;
    // (Even these patterns repeat, every 688 and 172 km: seen from space that shows. So parts of the
    // globe, too, take them from different places. Grains of one pixel are no clouds: softened.)
    float part = textureLod(uCloudNoise, place / 9.1e6 + 0.41, 0.0).r * 9.0;
    vec4 b = regional(p, 688000.0, 0.0, max(log2(foot / 5375.0) + 0.6, 1.0), part);
    vec4 c = regional(p, 172000.0, 0.37, max(log2(foot / 1344.0) + 0.8, 0.0), s.a * 2.5 + floor(part) * 7.0);
    float masses = (b.r - 0.52) * 0.9 + (b.g - 0.48) * 0.5 + (c.r - 0.52) * 0.7 + (c.g - 0.48) * 0.5;
    W.r = clamp(W.r + masses * mix(0.8, 1.5, smoothstep(0.2, 0.36, W.g)) * broken, 0.0, 1.0);
}

#endif
