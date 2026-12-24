// Lightning as light: flashes inside the clouds, and the channels that come down from them, which
// light up all that is around: clouds (clouds_volume.frag), ground and water (terrain.frag), rain,
// fog and air (atmosphere.frag). All places in the body frame, in metres.
#ifndef LIGHTNING_GLSL
#define LIGHTNING_GLSL

uniform int uFlashCount;
uniform vec4 uFlashes[8];   // in a cloud: where, and how much light falls on what is 1 km from it
uniform int uBoltCount;
uniform vec4 uBolts[16];    // four places along each channel to the ground, from the top, and the same (of a quarter of it)
uniform vec3 uFlashCol;
const float FLASH_FAR = 22000.0; // the air takes the light away over some such distance

// What falls on a surface at p facing N (up: away from the planet), and what it mirrors along R with
// a lobe as narrow as shin says.
float flashOn(vec3 p, vec3 N, vec3 up, vec3 R, float shin, out float glint) {
    float E = 0.0;
    glint = 0.0;
    for (int f = 0; f < uBoltCount; f++)
        for (int j = 0; j < 4; j++) {
            vec3 to = uBolts[f * 4 + j].xyz - p;
            float d = length(to), e = uBolts[f * 4 + j].w * exp(-d / FLASH_FAR) / (d * d * 1e-6 + 0.004);
            to /= max(d, 1.0);
            E += e * max(dot(N, to) * 0.92 + 0.08, 0.0);
            glint += 0.35 * e * pow(max(dot(R, to), 0.0), shin) * (shin + 2.0) / 6.2832; // (waves break most of it up)
        }
    for (int f = 0; f < uFlashCount; f++) { // the glow of the cloud around it
        vec3 to = uFlashes[f].xyz - p;
        float d = length(to), e = uFlashes[f].w * exp(-d / FLASH_FAR) / (d * d * 1e-6 + 1.0);
        E += e * (0.55 + 0.45 * dot(N, up));
        glint += e * pow(max(dot(R, to / max(d, 1.0)), 0.0), 5.0);
    }
    return E;
}

// Light from all sides at p.
float flashAt(vec3 p) {
    float E = 0.0;
    for (int f = 0; f < uBoltCount; f++) {
        vec3 to = 0.5 * (uBolts[f * 4 + 1].xyz + uBolts[f * 4 + 2].xyz) - p;
        float d2 = dot(to, to);
        E += 4.0 * uBolts[f * 4].w * exp(-sqrt(d2) / FLASH_FAR) / (d2 * 1e-6 + 0.15);
    }
    for (int f = 0; f < uFlashCount; f++) {
        vec3 to = uFlashes[f].xyz - p;
        float d2 = dot(to, to);
        E += uFlashes[f].w * exp(-sqrt(d2) / FLASH_FAR) / (d2 * 1e-6 + 1.0);
    }
    return E;
}

#ifdef HAZE_GLSL
uniform float uFlashAir; // (at night the eye makes out more of this faint light than of the glaring rest)

// What one source c (from the camera, body frame), of w W/m2 at 1 km, sends into a ray between ta and tb,
// per metre of it: by way of the molecules of the air, blue most of all (Rayleigh), and of the haze.
// ext: what the air takes away on the way there, so that a far flash turns reddish.
vec3 flashFrom(vec3 c, float w, float soft, vec3 rdB, float ta, float tb, vec3 sR, vec3 sM, vec3 ext) {
    // (1/distance^2 along the stretch, exactly: close to a bolt it is anything but even.)
    float b = dot(c, rdB), h = sqrt(max(dot(c, c) - b * b, soft * soft));
    float E = w * 1e6 * (atan((tb - b) / h) - atan((ta - b) / h)) / (h * max(tb - ta, 1.0));
    vec3 to = rdB * clamp(b, ta, tb) - c;
    float d = max(length(to), 1.0), cosA = -dot(to, rdB) / d;
    // (A part of it has been scattered before, and comes from all sides.)
    return E * exp(-ext * d) * (sR * (phaseRayleigh(cosA) + 0.02) + sM * (phaseMie(cosA, 0.6) + 0.02));
}

vec3 flashScatter(vec3 roB, vec3 rdB, float ta, float tb, vec3 sR, vec3 sM, vec3 ext, float under) {
    vec3 S = vec3(0.0);
    for (int j = 0; j < uBoltCount * 4; j++) S += under * flashFrom(uBolts[j].xyz - roB, uBolts[j].w, 130.0, rdB, ta, tb, sR, sM, ext);
    for (int f = 0; f < uFlashCount; f++) S += flashFrom(uFlashes[f].xyz - roB, uFlashes[f].w, 900.0, rdB, ta, tb, sR, sM, ext);
    return uFlashCol * uFlashAir * S;
}
#endif

#endif
