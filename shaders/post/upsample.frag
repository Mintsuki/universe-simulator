// 3x3 tent upsample, accumulated additively into the next larger level.
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uSrc;
uniform vec2 uSrcTexel;
uniform float uRadius;
uniform float uWeight;

void main() {
    vec2 o = uSrcTexel * uRadius;
    vec3 s = texture(uSrc, vUV + vec2(-o.x, o.y)).rgb + texture(uSrc, vUV + vec2(0, o.y)).rgb * 2.0 +
             texture(uSrc, vUV + vec2(o.x, o.y)).rgb + texture(uSrc, vUV + vec2(-o.x, 0)).rgb * 2.0 +
             texture(uSrc, vUV).rgb * 4.0 + texture(uSrc, vUV + vec2(o.x, 0)).rgb * 2.0 +
             texture(uSrc, vUV + vec2(-o.x, -o.y)).rgb + texture(uSrc, vUV + vec2(0, -o.y)).rgb * 2.0 +
             texture(uSrc, vUV + vec2(o.x, -o.y)).rgb;
    fragColor = vec4(s / 16.0 * uWeight, 1.0);
}
