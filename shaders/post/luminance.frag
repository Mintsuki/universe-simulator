// Downsampled luminance for auto exposure (read back asynchronously on the CPU).
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uSrc;
// Overflowed (inf) or broken (NaN) HDR values count as the brightest white,
// never as black.
vec3 sane(vec3 c) {
    return vec3(isnan(c.r) || isinf(c.r) ? 6e4 : c.r, isnan(c.g) || isinf(c.g) ? 6e4 : c.g, isnan(c.b) || isinf(c.b) ? 6e4 : c.b);
}

void main() {
    vec3 c = min(sane(texture(uSrc, vUV).rgb), vec3(6e4));
    fragColor = vec4(dot(c, vec3(0.2126, 0.7152, 0.0722)), 0.0, 0.0, 1.0);
}
