in vec3 vColor;
in float vSigma;
out vec4 fragColor;

void main() {
    vec2 p = (gl_PointCoord - 0.5) * ceil(vSigma * 6.0);
    float r2 = dot(p, p);
    float g = exp(-r2 / (2.0 * vSigma * vSigma));
    // A faint wide halo makes bright stars feel bright without bloom.
    fragColor = vec4(vColor * g, 0.0);
}
