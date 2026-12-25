$input a_position, a_texcoord0, a_indices, a_weight
$output v_velocityCurrent, v_velocityPrevious, v_texcoord0

// SKINNED MASKED velocity vertex stage: velocity_skinned.vs.sc, plus the
// texture coordinate the fragment stage tests the opacity mask at.
// Separate source because shaderc cannot guard $input lines.

#include <bgfx_shader.sh>
#include "skinning.sh"
#include "velocity_vertex.sh"

uniform mat4 u_velocityBones[SKIN_PALETTE_JOINTS];

void main() {
    vec4 local = vec4(skinned(SKIN_MATRIX(u_velocityBones), a_weight,
                              vec4(a_position, 1.0)), 1.0);
    vec4 world = velocity_world(uModel, local, a_position.y, u_velocityTime.x);
    vec4 previous = velocity_world(u_velocityPreviousModel, local, a_position.y,
                                   u_velocityTime.y);
    gl_Position = mul(uProjection, mul(uView, world));
    v_velocityCurrent = mul(u_velocityViewProjection, world);
    v_velocityPrevious = mul(u_velocityPreviousViewProjection, previous);
    v_texcoord0 = a_texcoord0;
}
