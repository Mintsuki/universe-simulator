// Screen-space rectangle given in NDC by uRect (x0,y0,x1,y1).
out vec2 vUV;
uniform vec4 uRect;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 0.5; // 0..1 over a 2-triangle strip
    p = vec2(gl_VertexID & 1, (gl_VertexID >> 1) & 1);
    vUV = p;
    gl_Position = vec4(mix(uRect.xy, uRect.zw, p), 0.0, 1.0);
}
