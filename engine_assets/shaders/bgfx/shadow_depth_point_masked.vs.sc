$input a_position, a_texcoord0
$output v_worldpos, v_texcoord0

// MASKED point-shadow depth vertex stage: shadow_depth_point.vs.sc for
// alpha-mask casters, plus the texture coordinate the fragment stage tests the
// material's opacity mask at.

#include <bgfx_shader.sh>
#include "shadow_vertex.sh"

void main() {
    vec4 worldPos = caster_world(a_position, a_position.y);
    v_worldpos = worldPos.xyz;
    v_texcoord0 = a_texcoord0;
    gl_Position = mul(u_lightViewProjection, worldPos);
}
