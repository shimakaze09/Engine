$input a_position
$output v_worldpos

// Shadow depth vertex stage of a point light's maps: hands the fragment stage
// the world position it measures the distance to the light from. Its variants
// are sources of their own, since shaderc cannot guard $input lines.

#include <bgfx_shader.sh>
#include "shadow_vertex.sh"

void main() {
    vec4 worldPos = caster_world(a_position, a_position.y);
    v_worldpos = worldPos.xyz;
    gl_Position = mul(u_lightViewProjection, worldPos);
}
