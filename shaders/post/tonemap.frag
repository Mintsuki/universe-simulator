// Bloom composite, white balance, filmic tone mapping and sRGB encoding. Luma
// goes to alpha for the anti-aliasing pass that follows.
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform float uBloomStrength;
uniform float uSaturation;
uniform vec3 uWhiteBalance; // partial adaptation to the local star's colour

vec3 acesFitted(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

vec3 linearToSrgb(vec3 c) {
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

// Overflowed (inf) or broken (NaN) HDR values count as the brightest white,
// never as black.
vec3 sane(vec3 c) {
    return vec3(isnan(c.r) || isinf(c.r) ? 6e4 : c.r, isnan(c.g) || isinf(c.g) ? 6e4 : c.g, isnan(c.b) || isinf(c.b) ? 6e4 : c.b);
}

void main() {
    vec3 c = sane(texture(uScene, vUV).rgb);
    vec3 bl = sane(texture(uBloom, vUV).rgb);
    c += bl * uBloomStrength;
    c = max(c, vec3(0.0)) * uWhiteBalance;
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = mix(vec3(l), c, uSaturation);
    c = acesFitted(c * 0.8);
    c = linearToSrgb(c);
    fragColor = vec4(c, dot(c, vec3(0.299, 0.587, 0.114)));
}
