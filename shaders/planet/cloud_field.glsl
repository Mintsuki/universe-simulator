// The clouds around the camera, worked out ahead (cloud_grid.comp, cloud_light.comp): the bodies of
// all of them, and how much light gets to each place, in three nested boxes that lie on the planet
// like tiles, each four times as wide as the one inside it or so. Whoever follows a ray through
// the clouds looks them up here, and only carves the billows himself.
//
// A box is a square of the tangent plane at uFieldN, straight up from there, and as high as the
// cloud layer, with more and closer slices near the base. It drifts along with the wind, so the
// patterns stand still in it.
#ifndef CLOUD_FIELD_GLSL
#define CLOUD_FIELD_GLSL

const int FIELD_BOXES = 3;
const float FIELD_N = 256.0, FIELD_Z = 64.0; // cells across, slices
const float FIELD_SQUASH = 1.6;              // height goes with this power of the slice

// Light is kept as exp(-optical depth / this): between a cell in the sun and one in the depth of a
// cloud the shadow then begins gradually, not with a step where the first cell ends.
const float FIELD_DIM = 22.0;

// Distances for which cloud_reach.comp knows how high the clouds reach, in parts of half a box. (A
// little less than the cells it looked at: what lies between two cells belongs to both.)
const vec4 FIELD_REACH = vec4(0.7, 2.7, 8.7, 26.7) / 64.0;

uniform int uFieldOn;
uniform vec3 uFieldN[3], uFieldE1[3], uFieldE2[3]; // middle and axes of each box (body frame)
uniform vec3 uFieldHalf;                           // half their widths (m)
uniform vec2 uFieldShift[3];                       // how far the wind has carried what is in them (m)

// Each box melts into the next between two distances from the camera (parts of its half width). They
// do not depend on where in the box the camera is, so that nothing changes when a box is laid anew;
// up to there it lies inside in any case.
const vec2 FIELD_MELT = vec2(0.4, 0.66);
// The box to use so far from the camera, and how much of the next one shows.
int fieldBox(float t, out float next) {
    for (int k = 0; k < FIELD_BOXES - 1; k++)
        if (t < FIELD_MELT.y * uFieldHalf[k]) {
            next = smoothstep(FIELD_MELT.x * uFieldHalf[k], FIELD_MELT.y * uFieldHalf[k], t);
            return k;
        }
    next = 0.0;
    return FIELD_BOXES - 1;
}

// Where a direction is in box k: -1..1 across; false: outside.
bool fieldPlace(int k, vec3 dirB, float baseR, out vec2 q) {
    float c = dot(dirB, uFieldN[k]);
    q = (vec2(dot(dirB, uFieldE1[k]), dot(dirB, uFieldE2[k])) * (baseR / max(c, 0.2)) + uFieldShift[k]) / uFieldHalf[k];
    return c > 0.5 && max(abs(q.x), abs(q.y)) < 0.985;
}
// Texture coordinates, all boxes in one stack. hf: height over that of the layer.
vec3 fieldUV(int k, vec2 q, float hf) {
    float z = clamp(pow(clamp(hf, 0.0, 1.0), 1.0 / FIELD_SQUASH) * FIELD_Z, 0.5, FIELD_Z - 0.5);
    return vec3(q * 0.5 + 0.5, (z + float(k) * FIELD_Z) / (FIELD_Z * 3.0));
}

#endif
