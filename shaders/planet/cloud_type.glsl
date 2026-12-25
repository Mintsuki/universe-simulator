// What the numbers of the weather map mean for the clouds, for all that draw them.
#ifndef CLOUD_TYPE_GLSL
#define CLOUD_TYPE_GLSL

// How high clouds of a type reach, as a fraction of the layer: stratus a few
// hundred metres, stratocumulus a kilometre, cumulus two or three, towering
// cumulus five or six, cumulonimbus all the way to the anvil.
float cloudTop(float type) {
    return 0.055 + 0.06 * smoothstep(0.0, 0.25, type) + 0.16 * smoothstep(0.28, 0.55, type) + 0.3 * smoothstep(0.55, 0.78, type) +
           0.425 * smoothstep(0.78, 0.97, type);
}

// Where the map says overcast the gaps close (heaps alone would leave a third of the sky free).
float cloudClosed(float cov) { return cov + 0.3 * smoothstep(0.7, 1.0, cov) + 0.25 * smoothstep(0.92, 1.0, cov); }

// The part of the sky that clouds of some cover and type hide, on average (measured from
// cloud_shape.glsl).
float cloudHides(vec4 W) {
    float t = min(W.g, 0.72), sc = 1.0 - abs(t - 0.2) / 0.17;
    return min((0.62 + 0.2 * max(sc, 0.0)) * pow(cloudClosed(clamp(W.r, 0.0, 1.0)), mix(1.7, 1.1, smoothstep(0.2, 0.6, t))), 0.97);
}

// Ordinary cumuli are one or two km across, drawn from the patterns at half the size; sheets and
// the wide towers from the full ones. How much of the small ones for a type:
float smallHeaps(float type) { return smoothstep(0.22, 0.34, type) * (1.0 - smoothstep(0.55, 0.72, type)); }

// How far the clouds are volumes, 1 to 0, along a ray that goes down (0: level, 1: straight down)
// from the camera: from there on they are a sheet (cloud_far.glsl). From above one sees little of
// their depth, and the sheet is the sharper of the two.
float cloudVolume(float t, float down) {
    float k = mix(1.0, 0.55, smoothstep(0.04, 0.3, down));
    return 1.0 - smoothstep(85000.0 * k, 145000.0 * k, t);
}

// From where on, by metres to the pixel, they have no height worth speaking of: 1 a sheet, 0 volumes (cloud_deep.glsl).
float cloudSheet(float px) { return smoothstep(1500.0, 3000.0, px); }

#endif
