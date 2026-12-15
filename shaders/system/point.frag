in vec3 vColor;
in float vSigma;
out vec4 fragColor;

void main() {
    vec2 p = (gl_PointCoord - 0.5) * ceil(vSigma * 6.0);
    float g = exp(-dot(p, p) / (2.0 * vSigma * vSigma));
    fragColor = vec4(vColor * g, 0.0);
}
