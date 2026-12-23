// Shows the gathered light of a comet (comet_*.frag): r dust, g gas, b ions, as the share of
// sunlight they send on (times 1e6).
#include "common/common.glsl"

in vec2 vUV;
out vec4 fragColor;

uniform sampler2D uLight;
uniform vec3 uSunDir;   // from the comet to the star
uniform vec3 uStar;     // its colour
uniform float uFlux;    // sunlight there (1: as at the Earth)
uniform float uReal;    // what a white screen there would shine with
uniform float uGain;    // how well faint things show
uniform float uMost;    // the brightest the squeezed picture gets

void main() {
    vec3 q = textureLod(uLight, vUV, 0.0).rgb * 1.0e-6;
    vec3 rd = rayDirFromNdc(vUV * 2.0 - 1.0);
    // Fine dust sends light on ahead more than aside: against the sun it glows.
    float c = dot(rd, uSunDir);
    q.r *= 0.7 + 0.5 * c * c + 5.0 * pow(max(c, 0.0), 14.0);
    float t = q.r + q.g + q.b;
    if (t < 1e-10) discard;
    vec3 hue = (q.r * uStar * vec3(1.0, 0.92, 0.78) + q.g * vec3(0.30, 1.0, 0.72) + q.b * vec3(0.30, 0.52, 1.0)) / t;
    float seen = 0.95 * pow(t * uFlux * 1.0e3, 0.40);
    seen = uMost * (1.0 - exp(-seen / uMost)) * uGain;
    fragColor = vec4(hue * (seen + min(t * uReal * exposure(), 50.0)), 0.0);
}
