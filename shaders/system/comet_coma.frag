// The coma: gas and dust streaming off the nucleus on all sides, thinning out with the
// square of the distance. How much of it lies along a line of sight has a closed form, so
// it is right from afar, from within, and with the nucleus in the way.
#include "common/common.glsl"

in vec2 vUV;
out vec4 fragColor;

uniform sampler2D uDepth;
uniform vec3 uCenter;   // of the nucleus, relative to the camera (m)
uniform float uAfrho;   // light it scatters times the distance from the line of sight (m)
uniform float uCore;    // inside this there is only the nucleus (m)
uniform float uReach;   // where the sunlight has blown the dust away (m)
uniform float uPixel;
uniform float uGas;

void main() {
    vec3 rd = rayDirFromNdc(vUV * 2.0 - 1.0);
    float along = dot(uCenter, rd), dist = length(uCenter);
    vec3 fwd = -vec3(uView[0][2], uView[1][2], uView[2][2]);
    float d = texelFetch(uDepth, ivec2(gl_FragCoord.xy) * 2, 0).r;
    float far = d > 0.0 ? viewZFromDepth(d) / max(dot(rd, fwd), 1e-4) : 1e30;
    float miss = length(uCenter - rd * along);
    float rho = max(max(miss, uCore), dist * uPixel * 0.7);
    float a = atan(clamp((far - along) / rho, -1e6, 1e6)) - atan(clamp(-along / rho, -1e6, 1e6));
    float column = max(a, 0.0) / 3.14159265 / rho;
    float dust = uAfrho * column * exp(-rho / (0.30 * uReach));
    // The gas glows by itself, green, till sunlight has broken its molecules up.
    float gas = uAfrho * uGas * column * exp(-rho / (0.10 * uReach)) * (1.0 - exp(-rho / (0.0012 * uReach)));
    fragColor = vec4(dust * 1.0e6, gas * 1.0e6, 0.0, 0.0);
}
