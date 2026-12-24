$input a_position, a_texcoord0, a_indices, a_weight
$output v_texcoord0

// Shadow depth vertex stage for skinned alpha-mask casters (MASKED,
// SKINNED): the pose, as in shadow_depth_skinned.vs.sc, plus the texture
// coordinate the fragment stage tests the material's opacity mask at.

#include <bgfx_shader.sh>
#include "skinning.sh"

uniform mat4 u_lightMVP;
uniform mat4 uBones[SKIN_PALETTE_JOINTS];

void main() {
    vec3 localPosition =
        skinned(SKIN_MATRIX(uBones), a_weight, vec4(a_position, 1.0));
    v_texcoord0 = a_texcoord0;
    gl_Position = mul(u_lightMVP, vec4(localPosition, 1.0));
}
