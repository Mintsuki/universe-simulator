in float vFade;
out vec4 fragColor;
uniform vec4 uColor;

void main() {
    // Orbits are UI overlays: constant display brightness regardless of exposure.
    fragColor = vec4(uColor.rgb * uColor.a * vFade, 0.0);
}
