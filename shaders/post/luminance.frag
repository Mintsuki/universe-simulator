// Downsampled luminance for auto exposure (read back asynchronously on the CPU).
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uSrc;
void main() {
    vec3 c = texture(uSrc, vUV).rgb;
    fragColor = vec4(dot(c, vec3(0.2126, 0.7152, 0.0722)), 0.0, 0.0, 1.0);
}
