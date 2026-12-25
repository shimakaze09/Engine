$input a_position

// Shadow depth vertex stage of the cascade and spot maps. Its variants are
// sources of their own, since shaderc cannot guard $input lines.

#include <bgfx_shader.sh>
#include "shadow_vertex.sh"

void main() {
    vec4 worldPos = caster_world(a_position, a_position.y);
    gl_Position = mul(u_lightViewProjection, worldPos);
}
