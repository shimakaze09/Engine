$input a_position, a_indices, a_weight
$output v_worldpos

// SKINNED point-shadow depth vertex stage: shadow_depth_point.vs.sc for a
// posed mesh (skinning.sh).

#include <bgfx_shader.sh>
#include "shadow_vertex.sh"
#include "skinning.sh"

uniform mat4 uBones[SKIN_PALETTE_JOINTS];

void main() {
    vec4 worldPos = caster_world(
        skinned(SKIN_MATRIX(uBones), a_weight, vec4(a_position, 1.0)),
        a_position.y);
    v_worldpos = worldPos.xyz;
    gl_Position = mul(u_lightViewProjection, worldPos);
}
