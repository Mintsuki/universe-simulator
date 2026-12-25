// Noise as seen in pixels of some size. Needs uNoise3D.
#ifndef NOISE_BLUR_GLSL
#define NOISE_BLUR_GLSL

// A pixel that looks at a layer at a flat angle (its sine) covers a long stretch of it. How much more to blur than when it
// looks straight at it: more than the middle between its width and its length, or the pattern beats against its own cells and
// there are fine slanted lines.
float slantBlur(float sine) { return pow(max(sine, 0.06), -0.78); }

float hcNoise(vec3 p, float period, float foot) { return textureLod(uNoise3D, p / period, max(log2(foot * 128.0 / period), 0.0)).r; }
float hcNoiseG(vec3 p, float period, float foot) { return textureLod(uNoise3D, p / period, max(log2(foot * 128.0 / period), 0.0)).g; }
// How much of the ups and downs of that noise (their standard deviation) a pixel of foot metres
// blurs away; and a limit set in it, softened by as much. A sharp one would leave specks of a
// patch of cloud that is getting too small to see, then nothing, instead of the thin veil it is
// from afar. (See also cloud_far.glsl.)
float hcLost(float period, float foot) { return 0.148 * min(0.28 * max(log2(foot * 128.0 / period), 0.0), 1.0); }
float hcStep(float a, float b, float x, float lost) { return smoothstep(a - 1.1 * lost, b + 1.1 * lost, x); }

#endif
