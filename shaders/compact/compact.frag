// Black holes and neutron stars: every pixel's light ray is followed backwards
// through the curved space around the object (Kerr metric, see kerr.glsl) until
// it falls in, hits the surface, or escapes to the sky. On the way it picks up
// the accretion disk wherever it crosses the equatorial plane (so the far side
// and the underside show above and below the shadow), jets and pulsar beams.
//
// Lengths are in units of M = GM/c^2; the photon energy is 1 at the camera.
#include "common/common.glsl"
#include "compact/kerr.glsl"

in vec2 vUV;
out vec4 fragColor;

uniform sampler2D uDepth;
uniform mat3 uWorldToSpin;    // world axes to spin axes (z: spin)
uniform vec3 uCamX;           // camera (M, spin axes)
uniform vec4 uTet0;           // camera tetrad, covariant (t, xyz): time ...
uniform vec4 uTetX, uTetY, uTetZ; // ... and the legs along the spin axes
uniform float uObjDist;       // camera to object (m): nearer scene surfaces stay in front
uniform float uObjScale;      // metres per M
uniform float uPxAngle;       // radians per pixel
uniform int uKind;            // 0 black hole, 1 neutron star

// Sky behind
uniform samplerCube uSky;     // galaxies and glow
uniform float uSkyGain;
layout(std430, binding = 6) readonly buffer StarBins { uint binStart[]; };
struct StarS { vec4 dirFlux; vec4 temp; };
layout(std430, binding = 7) readonly buffer StarList { StarS stars[]; };
uniform int uBinN;            // bins per cube face edge
uniform float uStarGain;
uniform float uSkyMag;        // 1: normal
// Bodies of the system behind the object
uniform int uBodyCount;
uniform vec4 uBodyPos[8];     // spin axes, M; w radius (M)
uniform vec4 uBodyCol[8];     // colour, radiance (scene units)
uniform float uBodyFlux[8];   // flux at the object (for the ones too small to resolve)

// Disk
uniform vec2 uDisk;           // inner and outer radius (M), 0 for none
uniform sampler2D uDiskT;     // local temperature (K) over log radius
uniform float uSunRad;        // visible radiance of a 5772 K surface (scene units)
uniform float uDiskGain;      // 1 physical
uniform vec4 uZone[20];       // per octave of radius: angle, phase, seed, contrast
uniform sampler3D uNoise3D;
// Jets or beams
uniform vec4 uJet;            // half opening angle, bulk speed (c), brightness, length (M)
uniform vec3 uJetAxis;        // spin axes, unit
uniform vec3 uJetCol;
uniform float uJetTime;
// Neutron star surface
uniform float uStarR;         // M
uniform float uStarT;         // K
uniform float uStarOmega;     // rad per M
uniform vec3 uMagAxis;        // spin axes, unit
uniform float uSpotT, uSpotCos; // polar caps

// Visible-band radiance of a black body, relative to the Sun's surface: at
// millions of kelvin nearly all of it is X-rays, and what we see grows only
// linearly with temperature.
float visible(float T) { return (exp(25923.0 / 5772.0) - 1.0) / max(exp(min(25923.0 / max(T, 300.0), 80.0)) - 1.0, 1e-6); }

float n3(vec3 p) { return textureLod(uNoise3D, p * 0.0625, 0.0).r; }
// The same averaged over a footprint, in noise cells.
float n3f(vec3 p, float foot) { return textureLod(uNoise3D, p * 0.0625, max(log2(foot * 8.0), 0.0)).r; }

// Clumps and filaments of the disk: patterns carried round at the local orbital
// speed, so they shear into trailing spirals and keep re-forming (two staggered
// phases per octave of radius). Contrast fades where the gas laps the hole too
// fast to follow by eye.
float diskPattern(float r, float phi, int k, float foot) {
    vec4 z = uZone[k];
    float rk = exp2(float(k) + 0.5);
    float Ok = 1.0 / (pow(rk, 1.5) + uSpin), O = 1.0 / (pow(r, 1.5) + uSpin);
    float P = 3.0 * 6.28318 / Ok;
    float s = 0.0;
    for (int i = 0; i < 2; i++) {
        float f = fract(z.y + 0.5 * float(i));
        float seed = z.z + (i == 0 ? 0.0 : 3.71) + (z.y + 0.5 * float(i) >= 1.0 ? 1.0 : 0.0) * 7.13;
        float a = phi - z.x - (O - Ok) * P * (f - 0.5);
        vec3 q = vec3(cos(a), sin(a), 0.0);
        float lr = log2(r);
        float fr = foot / r; // pixel over radius
        float n = n3f(vec3(q.xy * 2.2, lr * 7.0) + seed, fr * 7.0) * 0.55 + n3f(vec3(q.xy * 6.0, lr * 19.0) + seed * 1.7, fr * 19.0) * 0.3 +
                  n3f(vec3(q.xy * 15.0, lr * 47.0) + seed * 2.3, fr * 47.0) * 0.15;
        s += n * (1.0 - abs(2.0 * f - 1.0));
    }
    return mix(0.5, s, z.w);
}

// Light from the disk where the ray crosses it: radiance (scene units) and opacity.
vec4 diskLight(vec3 x, vec3 p, float pt) {
    float r = kerrRadius(x);
    if (uDisk.y <= 0.0 || r < uDisk.x || r > uDisk.y) return vec4(0.0);
    float lr = log(r / uDisk.x) / log(uDisk.y / uDisk.x);
    float T = texture(uDiskT, vec2(lr, 0.5)).r;
    // Gas on circular orbits: its clock and its angular speed.
    float s = pow(r, -1.5);
    float Om = 1.0 / (pow(r, 1.5) + uSpin);
    float ut = (1.0 + uSpin * s) / sqrt(max(1.0 - 3.0 / r + 2.0 * uSpin * s, 1e-4));
    float Lz = x.x * p.y - x.y * p.x;
    // Observed over emitted energy: Doppler shift, beaming and gravity in one.
    float g = 1.0 / max(ut * (-pt - Om * Lz), 1e-3);
    float phi = atan(x.y, x.x);
    float k = clamp(log2(r) - 0.5, 0.0, 18.0);
    int k0 = int(k);
    float foot = length(x - uCamX) * uPxAngle / clamp(abs(p.z), 0.12, 1.0);
    float n = mix(diskPattern(r, phi, k0, foot), diskPattern(r, phi, k0 + 1, foot), smoothstep(0.0, 1.0, fract(k)));
    float clump = smoothstep(0.2, 0.75, n);
    float bright = 0.35 + 1.5 * clump * clump;
    T *= pow(bright, 0.25);
    // A black body stays one: what arrives is that of temperature g T.
    float To = g * T;
    float muE = clamp(abs(p.z) * g, 0.0, 1.0); // cosine of the emission angle in the gas frame
    float limb = (1.0 + 2.06 * muE) / 2.2;
    vec3 L = blackbody(To) * visible(To) * uSunRad * uDiskGain * limb * bright;
    float edge = smoothstep(uDisk.x, uDisk.x * 1.04, r) * (1.0 - smoothstep(uDisk.y * 0.6, uDisk.y, r));
    float alpha = edge * mix(0.75, 1.0, clump) * mix(1.0, smoothstep(0.25, 0.6, n), smoothstep(0.3, 1.0, lr));
    return vec4(L, alpha);
}

// Glow of a jet or beam along a piece of the ray, a to b.
vec3 jetGlow(vec3 a, vec3 b) {
    if (uJet.z <= 0.0) return vec3(0.0);
    vec3 d = b - a;
    float len = length(d);
    if (len < 1e-5) return vec3(0.0);
    d /= len;
    // Closest approach of the segment to the axis line.
    float da = dot(d, uJetAxis);
    vec3 dp = d - uJetAxis * da, ap = a - uJetAxis * dot(a, uJetAxis);
    float t = clamp(-dot(ap, dp) / max(dot(dp, dp), 1e-6), 0.0, len);
    vec3 c = a + d * t;
    float z = dot(c, uJetAxis), h = abs(z);
    if (h < 1.5 || h > uJet.w * 1.5) return vec3(0.0);
    float w = 0.8 + h * tan(uJet.x);
    float dist = length(c - uJetAxis * z);
    float q = dist / w;
    if (q > 3.0) return vec3(0.0);
    float sinA = sqrt(max(1.0 - da * da, 1e-4));
    float path = min(len, w * 1.77 / sinA);
    // Moving towards us the plasma beams its light forwards. (d points away from the camera.)
    float cosT = -da * sign(z);
    float gam = 1.0 / sqrt(max(1.0 - uJet.y * uJet.y, 1e-4));
    float dop = 1.0 / (gam * (1.0 - uJet.y * cosT));
    float knots = 0.55 + 0.9 * n3(vec3(log2(h) * 5.0 - uJetTime, sign(z) * 3.0, dist / w * 2.0));
    float e = uJet.z / (w * w) * exp(-q * q) * path * knots * pow(dop, 2.5) * smoothstep(uJet.w * 1.5, uJet.w * 0.5, h);
    return uJetCol * e * uSunRad;
}

// Face and position on a cube map.
void cubeUv(vec3 d, out int face, out vec2 uv) {
    vec3 a = abs(d);
    if (a.x >= a.y && a.x >= a.z) { face = d.x > 0.0 ? 0 : 1; uv = d.yz / a.x; }
    else if (a.y >= a.z) { face = d.y > 0.0 ? 2 : 3; uv = d.xz / a.y; }
    else { face = d.z > 0.0 ? 4 : 5; uv = d.xy / a.z; }
}

// The sky in a (world) direction; dx, dy: how it changes across a pixel, which
// gives the magnification.
vec3 skyLight(vec3 d, vec3 dx, vec3 dy) {
    vec3 c = textureGrad(uSky, d, dx, dy).rgb * uSkyGain * exposure();
    float a = dot(dx, dx), b = dot(dx, dy), e = dot(dy, dy);
    float det = a * e - b * b;
    // Solid angle of a pixel without the lens over that with it.
    float mag = uPxAngle * uPxAngle / sqrt(max(det, 1e-24));
    float widest = sqrt(max(a, e));
    if (widest > 0.03) return c; // squeezed near the edge of the shadow: too faint and small to draw
    float dim = 1.0 - smoothstep(0.01, 0.03, widest);
    mag = min(mag, 400.0);
    int face;
    vec2 uv;
    cubeUv(d, face, uv);
    ivec2 bin = clamp(ivec2((uv * 0.5 + 0.5) * float(uBinN)), ivec2(0), ivec2(uBinN - 1));
    int id = (face * uBinN + bin.y) * uBinN + bin.x;
    uint i1 = min(binStart[id + 1], binStart[id] + 160u);
    float faintest = 9.0e-8 / mag;
    for (uint i = binStart[id]; i < i1; i++) {
        if (stars[i].dirFlux.w < faintest) break; // (brightest first)
        vec3 q = stars[i].dirFlux.xyz - d;
        if (dot(q, q) > 1.0e-3) continue;
        // Where the star falls in this pixel's neighbourhood.
        float qx = dot(q, dx), qy = dot(q, dy);
        vec2 px = vec2(e * qx - b * qy, a * qy - b * qx) / max(det, 1e-24);
        float r2 = dot(px, px);
        if (r2 > 100.0) continue;
        // Same look as the unlensed sprites (stars.vert), with the flux magnified.
        float v = pow(stars[i].dirFlux.w * mag / 6.4e-3, 0.6) * 3.0 * uStarGain;
        float sigma = min(0.6 * pow(max(v, 1.0), 0.09), 3.0);
        float peak = v / (2.0 * PI * sigma * sigma);
        if (peak > 1.0) peak = 1.0 + log(peak) * 0.6;
        c += blackbody(stars[i].temp.x) * dim * peak * exp(-r2 / (2.0 * sigma * sigma));
    }
    return c;
}

// Stars and planets of the system along the escaping ray (spin axes, M).
bool bodyLight(vec3 x, vec3 d, inout vec3 col) {
    float best = 1e30;
    int hit = -1;
    for (int i = 0; i < uBodyCount; i++) {
        vec3 c = uBodyPos[i].xyz - x;
        float t = dot(c, d);
        if (t < 0.0 || t > best) continue;
        float d2 = dot(c, c) - t * t;
        if (d2 < uBodyPos[i].w * uBodyPos[i].w) { best = t; hit = i; }
    }
    if (hit < 0) return false;
    vec3 c = uBodyPos[hit].xyz - x;
    float mu = sqrt(max(1.0 - (dot(c, c) - pow(dot(c, d), 2.0)) / (uBodyPos[hit].w * uBodyPos[hit].w), 0.0));
    col = uBodyCol[hit].rgb * min(uBodyCol[hit].w * exposure(), 250.0) * (0.4 + 0.6 * mu);
    return true;
}

void main() {
    vec2 ndc = vUV * 2.0 - 1.0;
    vec3 rdW = rayDirFromNdc(ndc);
    vec3 rd = uWorldToSpin * rdW;
    float depth = texelFetch(uDepth, ivec2(gl_FragCoord.xy), 0).r;
    vec3 fwd = -vec3(uView[0][2], uView[1][2], uView[2][2]);
    float tScene = depth > 0.0 ? viewZFromDepth(depth) / max(dot(rdW, fwd), 1e-4) : 1e30;
    bool front = tScene < uObjDist; // something stands before the object

    float rCam = length(uCamX);
    float rh = 1.0 + sqrt(1.0 - uSpin * uSpin);
    vec3 nCam = uCamX / rCam;
    float c0 = dot(nCam, rd); // -1: straight at the object
    float bImp = rCam * sqrt(max(1.0 - c0 * c0, 0.0));

    vec3 col = vec3(0.0);
    float trans = 1.0;
    vec3 outX = uCamX, outD = rd; // the ray as it leaves
    bool fell = false;
    bool plain = false;           // hardly bent: keep what is drawn already

    float need = c0 < 0.0 ? bImp : rCam; // closest approach
    if (need > 45.0) {
        // Weak field: straight in, bent once at the closest approach (to second
        // order, with the drag of the spin), straight out.
        float shrink = sqrt(1.0 - 2.0 / rCam); // rulers of the camera are longer radially
        vec3 dr = nCam * c0;
        vec3 d = normalize(rd - dr + dr * shrink);
        float c = dot(nCam, d);
        vec3 perp = uCamX - d * dot(uCamX, d); // from the hole to the ray
        float b = length(perp);
        vec3 toHole = -perp / b;
        float Lz = cross(uCamX, -d).z / b; // light travels along -d
        float ang = (1.0 - c) * (1.0 - c) * (2.0 + c) / b + (15.0 * PI / 4.0 - 4.0 * uSpin * Lz) / (b * b) * 0.5 * (1.0 - c);
        outD = normalize(d * cos(ang) + toHole * sin(ang));
        vec3 mid = c < 0.0 ? uCamX - d * dot(uCamX, d) : uCamX;
        outX = mid;
        // Where it meets the disk, along the gently curving path: measured along d
        // from the closest approach, it has sagged towards the hole by
        // y(s) = (F(s) - F(s0) - g(c0) (s - s0)) / b, F = 2 rho - b^2 / rho, g(c) = c (3 - c^2).
        if (uDisk.y > 0.0) {
            vec3 mid0 = uCamX - d * dot(uCamX, d);
            float s0 = dot(uCamX, d), g0 = c * (3.0 - c * c);
            float F0 = 2.0 * rCam - b * b / rCam;
            float s = abs(d.z) > 1e-7 ? -mid0.z / d.z : 1e30, th = 0.0;
            for (int k = 0; k < 4 && s < 1e29; k++) {
                float ss = max(s, s0), rho = sqrt(ss * ss + b * b), cs = ss / rho;
                float y = (2.0 * rho - b * b / rho - F0 - g0 * (ss - s0)) / b;
                th = (cs * (3.0 - cs * cs) - g0) / b;
                float dz = d.z + toHole.z * th; // slope there
                float zAt = mid0.z + d.z * ss + toHole.z * y;
                if (abs(dz) < 1e-7) { s = 1e30; break; }
                s = ss - zAt / dz;
            }
            if (s > s0 && s < 1e7) {
                float rho = sqrt(s * s + b * b);
                float y = (2.0 * rho - b * b / rho - F0 - g0 * (s - s0)) / b;
                vec3 q = mid0 + d * s + toHole * y;
                vec4 dl = diskLight(vec3(q.xy, 0.0), -normalize(d + toHole * th), -1.0);
                col += dl.rgb * dl.a;
                trans *= 1.0 - dl.a;
            }
        }
        // Jets on both legs.
        for (int leg = 0; leg < 2; leg++) {
            vec3 a = leg == 0 ? uCamX : mid, dir = leg == 0 ? d : outD;
            float tmax = leg == 0 ? (c < 0.0 ? -dot(uCamX, d) : 0.0) : 1e7;
            if (tmax <= 0.0) continue;
            col += jetGlow(a, a + dir * min(tmax, uJet.w * 4.0 + rCam));
        }
        plain = ang < uPxAngle * 0.15 && trans > 0.9999 && dot(col, vec3(1.0)) * exposure() < 1e-5;
    } else {
        // Strong field: integrate, backwards in time.
        Photon g;
        g.x = uCamX;
        g.t = 0.0;
        vec4 pm = uTet0 - rd.x * uTetX - rd.y * uTetY - rd.z * uTetZ;
        g.pt = pm.x;
        g.p = pm.yzw;
        float rOut = max(rCam * 1.02, 50.0);
        // Inside the innermost photon orbit nothing moving inwards turns back.
        float rph = 2.0 * (1.0 + cos(2.0 / 3.0 * acos(-uSpin)));
        float rFall = rh + 0.45 * (rph - rh);
        float r = rCam;
        float jitter = interleavedGradientNoise(gl_FragCoord.xy);
        for (int i = 0; i < 220; i++) {
            float h = max(0.21 * (r - 0.8 * rh), 0.02);
            if (i == 0) h *= 0.6 + 0.4 * jitter;
            // Finer where the ray skims the plane of a disk.
            Photon n = geodesicStep(g, -h);
            float rn = kerrRadius(n.x);
            if (uKind == 1 && rn < uStarR) {
                // On to the surface.
                float s = (r - uStarR) / max(r - rn, 1e-6);
                n = geodesicStep(g, -h * s);
                vec3 u = normalize(n.x);
                float Lz = n.x.x * n.p.y - n.x.y * n.p.x;
                float rho2 = dot(n.x.xy, n.x.xy);
                float ut = 1.0 / sqrt(max(1.0 - 2.0 / uStarR - uStarOmega * uStarOmega * rho2, 0.05));
                float gs = 1.0 / max(ut * (-n.pt - uStarOmega * Lz), 1e-3);
                float cap = smoothstep(uSpotCos - 0.02, uSpotCos + 0.02, abs(dot(u, uMagAxis)));
                float mott = n3(u * 9.0 + 3.0) * 0.6 + n3(u * 27.0) * 0.4;
                float T = mix(uStarT * (0.94 + 0.12 * mott), uSpotT, cap) * gs;
                vec3 dx;
                float dt;
                vec3 dp;
                geodesicRates(n, dx, dt, dp);
                float mu = clamp(dot(normalize(dx), u), 0.0, 1.0);
                col += trans * blackbody(T) * visible(T) * uSunRad * (0.45 + 0.55 * mu);
                trans = 0.0;
                break;
            }
            if (uDisk.y > 0.0 && g.x.z * n.x.z < 0.0) {
                float s = g.x.z / (g.x.z - n.x.z);
                Photon m = geodesicStep(g, -h * s);
                // The step is not quite straight: one correction.
                s = clamp(s + m.x.z / (g.x.z - n.x.z), 0.0, 1.0);
                m = geodesicStep(g, -h * s);
                vec4 dl = diskLight(m.x, m.p, m.pt);
                col += trans * dl.rgb * dl.a;
                trans *= 1.0 - dl.a;
            }
            col += trans * jetGlow(g.x, n.x);
            g = n;
            r = rn;
            if (trans < 0.004) break;
            if (uKind == 0 && r < rFall) { fell = true; break; }
            if (r > rOut) break;
        }
        if (uKind == 0 && r < 8.0 && !fell && trans > 0.004) fell = true; // still circling: lost
        vec3 dx;
        float dt;
        vec3 dp;
        geodesicRates(g, dx, dt, dp);
        outD = normalize(-dx);
        outX = g.x;
        float rr = length(outX), c = clamp(dot(outX / rr, outD), -1.0, 1.0);
        float b = rr * sqrt(max(1.0 - c * c, 1e-6));
        float ang = (1.0 - c) * (1.0 - c) * (2.0 + c) / b;
        vec3 perp = outX - outD * dot(outX, outD);
        outD = normalize(outD * cos(ang) - perp / max(length(perp), 1e-6) * sin(ang));
        // On its straight way out it can still meet the outer disk.
        float tz = abs(outD.z) > 1e-7 ? -outX.z / outD.z : -1.0;
        if (!fell && trans > 0.004) {
            if (tz > 0.0) {
                vec4 dl = diskLight(outX + outD * tz, -outD, -1.0);
                col += trans * dl.rgb * dl.a;
                trans *= 1.0 - dl.a;
            }
            col += trans * jetGlow(outX, outX + outD * (uJet.w * 4.0));
        }
    }

    vec3 dw = transpose(uWorldToSpin) * outD;
    vec3 ddx = dFdx(dw), ddy = dFdy(dw); // (outside of any branch)
    if (front || plain) discard;
    vec3 c = col * exposure();
    if (!fell && trans > 0.004) {
        vec3 body = vec3(0.0);
        if (bodyLight(outX, outD, body)) c += trans * body;
        else c += trans * skyLight(dw, ddx, ddy);
    }
    fragColor = vec4(min(c, vec3(2e4)), 1.0);
}
