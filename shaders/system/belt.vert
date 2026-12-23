// The dots of an asteroid belt: each follows its own ellipse, worked out here.
#include "common/common.glsl"

layout(location = 0) in vec4 aShape; // semi-major axis (AU), eccentricity, tilt, node (rad)
layout(location = 1) in vec4 aPhase; // argument of the pericentre, mean anomaly at the base time, mean motion (rad per 1e6 s), brightness

uniform vec3 uCenter;  // the star, relative to the camera (AU)
uniform mat3 uFrame;
uniform float uSince;  // time since the base time (1e6 s)
uniform vec3 uColor;

out vec3 vColor;
out float vSigma;

vec3 turnZ(vec3 p, float a) { float c = cos(a), s = sin(a); return vec3(c * p.x - s * p.y, s * p.x + c * p.y, p.z); }

void main() {
    float a = aShape.x, e = aShape.y;
    float M = mod(aPhase.y + aPhase.z * uSince, 6.2831853), E = M;
    for (int i = 0; i < 5; i++) E -= (E - e * sin(E) - M) / (1.0 - e * cos(E));
    vec3 p = vec3(a * (cos(E) - e), a * sqrt(1.0 - e * e) * sin(E), 0.0);
    p = turnZ(p, aPhase.x);
    float ci = cos(aShape.z), si = sin(aShape.z);
    p = vec3(p.x, ci * p.y - si * p.z, si * p.y + ci * p.z);
    vec3 rel = uCenter + uFrame * turnZ(p, aShape.w);
    float d = length(rel);
    // (Up close there would be nothing where the dot is: these are far apart, and small.)
    float near = smoothstep(0.004, 0.03, d);
    vSigma = 0.62;
    vColor = uColor * aPhase.w * near * mix(1.0, 0.55, smoothstep(0.5, 6.0, d));
    gl_PointSize = 4.0;
    vec4 clip = uViewProj * vec4(rel * 1.495978707e11, 1.0);
    if (near <= 0.0) clip = vec4(2.0, 2.0, 2.0, 1.0);
    gl_Position = clip;
}
