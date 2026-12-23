in vec2 vQ;
out vec4 fragColor;
uniform vec3 uColor;     // pre-exposed intensity at the centre
uniform float uCore;     // relative size of the inner glow
uniform float uDisc;     // radius of the star's disc in this quad (0: a point)
uniform float uSpikes;   // strength of the diffraction spikes

void main() {
    float r = length(vQ);
    if (r > 1.0) discard;
    float a = atan(vQ.y, vQ.x);
    // Glow measured from the edge of the disc, fading over the disc itself.
    float e = max(r - uDisc, 0.0);
    float inner = uDisc > 0.0 ? exp(-e / (uDisc * 0.22)) : exp(-e * e / (uCore * uCore));
    float halo = inner + 0.15 * exp(-e * 6.0) + 0.02 * pow(max(0.0, 1.0 - r), 3.0);
    halo *= mix(1.0, 0.05, smoothstep(-0.004, 0.01, uDisc - r) * step(1e-4, uDisc));
    // Faint diffraction spikes: thin, tapering, a few pixels wide at most.
    float dq = min(abs(vQ.x), abs(vQ.y));
    float spikes = exp(-dq * dq / (2.0e-5 + 1.0e-5 * uDisc)) * exp(-r * 5.0) * 0.6 * uSpikes;
    float w = (halo + spikes) * smoothstep(1.0, 0.6, r);
    fragColor = vec4(uColor * w, 0.0);
}
