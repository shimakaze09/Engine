// Four-joint linear-blend skinning, the one copy every vertex stage of a
// posed mesh applies: the lit, velocity and shadow passes'. A stage declares
// its pass's palette under a name of its own and takes a_indices and a_weight.

#ifndef ENGINE_SKINNING_SH
#define ENGINE_SKINNING_SH

// kMaxSkinPaletteJoints, the most joints one palette holds.
#define SKIN_PALETTE_JOINTS 128

// The matrix that carries the vertex from the rest pose to the pose `_palette`
// holds. A macro, since shaderc hands a stage's inputs to main alone.
#define SKIN_MATRIX(_palette)                  \
    (a_weight.x * _palette[int(a_indices.x)] + \
     a_weight.y * _palette[int(a_indices.y)] + \
     a_weight.z * _palette[int(a_indices.z)] + \
     a_weight.w * _palette[int(a_indices.w)])

// A place (w 1) or a direction (w 0) of the rest pose, moved by `skin`. A
// vertex no joint holds stays where it is: its matrix is all zeros.
vec3 skinned(mat4 skin, vec4 weight, vec4 rest) {
    return (dot(weight, vec4_splat(1.0)) > 0.0) ? mul(skin, rest).xyz
                                                : rest.xyz;
}

#endif // ENGINE_SKINNING_SH
