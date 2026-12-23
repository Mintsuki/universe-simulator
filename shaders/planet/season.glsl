// How far temperatures stand from their yearly mean now, by latitude (from
// weather::season(), src/planet/weather.cpp).
#ifndef SEASON_GLSL
#define SEASON_GLSL

uniform vec4 uSeason[33]; // C: land, sea, lakes; trend of the land (-1 cooling .. 1 warming)

vec4 seasonAt(float lat) {
    float x = clamp((lat / 3.14159265 + 0.5) * 32.0, 0.0, 31.999);
    int i = int(x);
    return mix(uSeason[i], uSeason[i + 1], x - float(i));
}

#endif
