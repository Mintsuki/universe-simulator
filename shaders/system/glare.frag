in vec2 vQ;
out vec4 fragColor;
uniform vec3 uColor;     // pre-exposed intensity at the centre
uniform float uCore;     // relative size of the inner glow

void main() {
    float r = length(vQ);
    if (r > 1.0) discard;
    float a = atan(vQ.y, vQ.x);
    float halo = exp(-r * r / (uCore * uCore)) + 0.15 * exp(-r * 6.0) + 0.02 * pow(max(0.0, 1.0 - r), 3.0);
    // Faint diffraction spikes.
    float spikes = pow(abs(cos(a * 2.0)), 300.0) * exp(-r * 3.5) * 0.6;
    float w = (halo + spikes) * smoothstep(1.0, 0.7, r);
    fragColor = vec4(uColor * w, 0.0);
}
