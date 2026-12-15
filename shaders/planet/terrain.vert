// Terrain chunk vertices: a shared 33x33 grid (plus skirt ring) reading
// positions from the chunk pool. One instance per visible chunk.
#include "common/common.glsl"

layout(location = 0) in vec3 aGrid; // grid x, grid y (0..64), skirt flag

struct ChunkInst {
    vec4 refRel;  // xyz: chunk reference point relative to the camera (world, m); w: pool layer
    vec4 dir0;    // xyz: chunk centre direction (body frame); w: skirt depth (m)
    vec4 info;    // x: level
};
layout(std430, binding = 4) readonly buffer Chunks { ChunkInst chunks[]; };

uniform sampler2DArray uPoolP;
uniform mat3 uBodyRot;

out vec3 vTex;
out vec3 vWorldRel;
out vec3 vBodyRel;
flat out float vLayer;
flat out float vLevel;
out float vSkirt;

void main() {
    ChunkInst ci = chunks[gl_InstanceID];
    ivec2 tc = ivec2(aGrid.xy);
    int layer = int(ci.refRel.w + 0.5);
    vec4 p = texelFetch(uPoolP, ivec3(tc, layer), 0);
    vec3 P = p.xyz;
    if (aGrid.z > 0.5) P -= ci.dir0.xyz * ci.dir0.w;
    vec3 refBody = transpose(uBodyRot) * ci.refRel.xyz;
    vBodyRel = refBody + P;
    vWorldRel = ci.refRel.xyz + uBodyRot * P;
    vTex = vec3((vec2(tc) + 0.5) / 65.0, float(layer));
    vLayer = float(layer);
    vLevel = ci.info.x;
    vSkirt = aGrid.z;
    gl_Position = uViewProj * vec4(vWorldRel, 1.0);
}
