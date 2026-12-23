// Final pass: edge anti-aliasing on the tone-mapped image (luma edge search in
// the manner of FXAA), light sharpening of smooth areas, and dithering. Empty
// sky is left alone so point stars stay crisp.
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uSrc;    // display-encoded colour, luma in alpha
uniform sampler2D uDepth;  // reversed Z: 0 = nothing drawn
uniform float uSharpen;

vec4 at(ivec2 p) { return texelFetch(uSrc, clamp(p, ivec2(0), textureSize(uSrc, 0) - 1), 0); }
float lumaAt(vec2 uv) { return textureLod(uSrc, uv, 0.0).a; }
float depthAt(ivec2 p) { return texelFetch(uDepth, clamp(p, ivec2(0), textureSize(uDepth, 0) - 1), 0).r; }

vec3 dither(vec3 c) {
    // Triangular noise against banding in dark gradients.
    vec2 p = gl_FragCoord.xy;
    float n1 = fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
    float n2 = fract(sin(dot(p, vec2(39.3468, 11.135))) * 24634.6345);
    return c + (n1 + n2 - 1.0) / 255.0;
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec2 texel = 1.0 / vec2(textureSize(uSrc, 0));
    vec4 m = at(p);
    vec4 cn = at(p + ivec2(0, 1)), cs = at(p + ivec2(0, -1)), ce = at(p + ivec2(1, 0)), cw = at(p + ivec2(-1, 0));
    float n = cn.a, s = cs.a, e = ce.a, w = cw.a;
    if (max(max(depthAt(p), max(depthAt(p + ivec2(1, 0)), depthAt(p - ivec2(1, 0)))),
            max(depthAt(p + ivec2(0, 1)), depthAt(p - ivec2(0, 1)))) <= 0.0) {
        fragColor = vec4(dither(m.rgb), 1.0);
        return;
    }
    float lo = min(m.a, min(min(n, s), min(e, w))), hi = max(m.a, max(max(n, s), max(e, w)));
    float range = hi - lo;
    if (range < max(0.03, hi * 0.1)) {
        // No edge here: a touch of sharpening, limited to the local range.
        vec3 c = m.rgb + (m.rgb - (cn.rgb + cs.rgb + ce.rgb + cw.rgb) * 0.25) * uSharpen;
        c = clamp(c, min(m.rgb, min(min(cn.rgb, cs.rgb), min(ce.rgb, cw.rgb))) - 0.01, max(m.rgb, max(max(cn.rgb, cs.rgb), max(ce.rgb, cw.rgb))) + 0.01);
        fragColor = vec4(dither(c), 1.0);
        return;
    }
    float ne = at(p + ivec2(1, 1)).a, nw = at(p + ivec2(-1, 1)).a, se = at(p + ivec2(1, -1)).a, sw = at(p + ivec2(-1, -1)).a;
    // Blend for features thinner than a pixel.
    float avg = (2.0 * (n + s + e + w) + ne + nw + se + sw) / 12.0;
    float sub = clamp(abs(avg - m.a) / range, 0.0, 1.0);
    sub = smoothstep(0.0, 1.0, sub);
    sub = sub * sub * 0.6;
    // Edge orientation from second differences.
    float eh = abs(nw + sw - 2.0 * w) + 2.0 * abs(n + s - 2.0 * m.a) + abs(ne + se - 2.0 * e);
    float ev = abs(nw + ne - 2.0 * n) + 2.0 * abs(w + e - 2.0 * m.a) + abs(sw + se - 2.0 * s);
    bool horiz = eh >= ev;
    float l1 = horiz ? s : w, l2 = horiz ? n : e;
    float g1 = abs(l1 - m.a), g2 = abs(l2 - m.a);
    float stepLen = horiz ? texel.y : texel.x;
    float lavg;
    if (g1 >= g2) {
        stepLen = -stepLen;
        lavg = 0.5 * (l1 + m.a);
    } else {
        lavg = 0.5 * (l2 + m.a);
    }
    float grad = 0.25 * max(g1, g2);
    vec2 uv = vUV;
    if (horiz) uv.y += stepLen * 0.5; else uv.x += stepLen * 0.5;
    vec2 dir = horiz ? vec2(texel.x, 0.0) : vec2(0.0, texel.y);
    // Walk along the edge both ways until it ends.
    vec2 a = uv - dir, b = uv + dir;
    float ea = lumaAt(a) - lavg, eb = lumaAt(b) - lavg;
    bool da = abs(ea) >= grad, db = abs(eb) >= grad;
    for (int i = 0; i < 9 && !(da && db); i++) {
        float k = i < 3 ? 1.0 : (i < 6 ? 2.0 : 4.0);
        if (!da) { a -= dir * k; ea = lumaAt(a) - lavg; da = abs(ea) >= grad; }
        if (!db) { b += dir * k; eb = lumaAt(b) - lavg; db = abs(eb) >= grad; }
    }
    float la = horiz ? vUV.x - a.x : vUV.y - a.y, lb = horiz ? b.x - vUV.x : b.y - vUV.y;
    bool aCloser = la < lb;
    float off = 0.5 - min(la, lb) / (la + lb);
    bool centreBelow = m.a < lavg;
    if (((aCloser ? ea : eb) < 0.0) == centreBelow) off = 0.0;
    off = max(off, sub);
    vec2 fuv = vUV;
    if (horiz) fuv.y += off * stepLen; else fuv.x += off * stepLen;
    fragColor = vec4(dither(textureLod(uSrc, fuv, 0.0).rgb), 1.0);
}
