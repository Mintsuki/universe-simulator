// Terrain chunks drawn into a shadow map: seen from the sun in parallel
// projection. Chunk references are given in the cascade's own axes (right, up,
// towards the sun), so precision holds anywhere on the planet.
layout(location = 0) in vec3 aGrid; // grid x, grid y (0..64), skirt flag

struct ChunkInst {
    vec4 refRel;  // xyz: chunk reference point in the cascade's axes (m); w: pool layer
    vec4 dir0;    // xyz: chunk centre direction (body frame); w: skirt depth (m)
    vec4 info;    // part of the grid to draw: least x, y, greatest x, y
};
layout(std430, binding = 4) readonly buffer Chunks { ChunkInst chunks[]; };

uniform sampler2DArray uPoolP;
uniform mat3 uRot;    // body frame to cascade axes
uniform vec2 uScale;  // half width, half depth (m)

void main() {
    ChunkInst ci = chunks[gl_InstanceID];
    ivec2 g = ivec2(clamp(aGrid.xy, ci.info.xy, ci.info.zw));
    vec3 P = texelFetch(uPoolP, ivec3(g, int(ci.refRel.w + 0.5)), 0).xyz;
    if (aGrid.z > 0.5) P -= ci.dir0.xyz * ci.dir0.w;
    vec3 q = uRot * P + ci.refRel.xyz;
    gl_Position = vec4(q.xy / uScale.x, 0.5 - 0.5 * q.z / uScale.y, 1.0);
}
