// The patterns the main clouds are made of repeat every 16 and 43 km. Close by nobody can tell,
// but from orbit a wide deck would look knitted. So broken clouds gather in banks 60 to 170 km
// across, with fewer between, and the patterns are pulled out of line by many kilometres
// from one place to the next. The same for the volume (cloud_shape.glsl) and the sheet that
// stands for it from afar (cloud_far.glsl). Needs uCloudNoise.
#ifndef CLOUD_BANKS_GLSL
#define CLOUD_BANKS_GLSL

vec3 gWarp = vec3(0.0); // add to a place before looking it up in the patterns

// p: place on the base sphere, drifted with the wind (body frame, m); W: its weather.
void cloudBanks(vec3 p, float foot, inout vec4 W) {
    // (Smoothed: anything steeper would draw single clouds out into slivers.)
    vec4 b = textureLod(uCloudNoise, p / 688000.0, max(log2(foot / 5375.0), 2.7));
    // (Not in closed decks: the weather has shaped those, and holes in them would be mere blots.)
    W.r = clamp(W.r + 0.6 * (b.r - 0.52) * smoothstep(0.0, 0.3, W.r) * smoothstep(0.85, 0.45, W.r), 0.0, 1.0);
    gWarp = (b.rgb - 0.5) * 34000.0;
}

#endif
