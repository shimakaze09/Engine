$input a_position, a_indices, a_weight

// SKINNED shadow depth vertex stage: the pose (skinning.sh), then the
// CPU-combined light MVP. Separate source because shaderc cannot guard
// $input lines.

#include <bgfx_shader.sh>
#include "skinning.sh"

uniform mat4 u_lightMVP;
uniform mat4 uBones[SKIN_PALETTE_JOINTS];

void main() {
    vec3 localPosition =
        skinned(SKIN_MATRIX(uBones), a_weight, vec4(a_position, 1.0));
    gl_Position = mul(u_lightMVP, vec4(localPosition, 1.0));
}
