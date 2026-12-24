// Shared definitions for all scene shaders.
#ifndef COMMON_GLSL
#define COMMON_GLSL

const float PI = 3.14159265358979;

layout(std140, binding = 0) uniform FrameUBO {
    mat4 uProj;          // reversed-Z infinite projection
    mat4 uView;          // rotation only (camera at origin)
    mat4 uViewProj;
    mat4 uInvViewProj;
    vec4 uViewport;      // width, height, 1/width, 1/height
    vec4 uCamInfo;       // near, tan(fovY/2), aspect, pixel solid angle
    vec4 uExposureTime;  // pre-exposure, time (seconds, wrapped), star gain, frame index
};

float exposure() { return uExposureTime.x; }

// World-space direction (camera-relative) for a pixel in normalised device coords.
vec3 rayDirFromNdc(vec2 ndc) {
    vec4 p = uInvViewProj * vec4(ndc, 0.5, 1.0);
    return normalize(p.xyz / p.w);
}

// Linear view distance along -Z from a reversed-Z depth value.
float pxRad() { return sqrt(uCamInfo.w); } // how wide a pixel looks (rad)
float viewZFromDepth(float d) { return uCamInfo.x / max(d, 1e-30); }

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float interleavedGradientNoise(vec2 pix) {
    return fract(52.9829189 * fract(dot(pix, vec2(0.06711056, 0.00583715))));
}

vec3 blackbody(float t) {
    // Approximate Planckian locus in linear RGB, max component 1.
    t = clamp(t, 1000.0, 40000.0) / 100.0;
    float r = t <= 66.0 ? 1.0 : clamp(1.29293618606 * pow(t - 60.0, -0.1332047592), 0.0, 1.0);
    float g = t <= 66.0 ? clamp(0.39008157876 * log(t) - 0.63184144378, 0.0, 1.0)
                        : clamp(1.12989086089 * pow(t - 60.0, -0.0755148492), 0.0, 1.0);
    float b = t >= 66.0 ? 1.0 : (t <= 19.0 ? 0.0 : clamp(0.54320678911 * log(t - 10.0) - 1.19625408914, 0.0, 1.0));
    vec3 c = pow(vec3(r, g, b), vec3(2.2));
    c /= vec3(1.0, 0.8975, 0.8061); // white balance at 5800 K
    return c / max(c.r, max(c.g, c.b));
}

#endif
