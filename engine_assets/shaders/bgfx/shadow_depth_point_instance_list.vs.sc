$input a_position
$output v_worldpos

// Point-shadow depth vertex stage of a GPU instance set's casters: each
// draw instance is the set instance the face's list names
// (instance_list_fetch.sh), so u_lightMVP is the face's view-projection
// alone. Hands shadow_depth_point.fs.sc the world position it measures
// the light distance from; separate source because shaderc cannot guard
// $input lines.

// bgfx_compute.sh, which includes bgfx_shader.sh, declares the buffer
// macros the list is read with.
#include <bgfx_compute.sh>
#include "instance_list_fetch.sh"

uniform mat4 u_lightMVP;

void main() {
    mat4 model = listed_instance_model(listed_instance(uint(gl_InstanceID)));
    vec4 worldPos = mul(model, vec4(a_position, 1.0));
    v_worldpos = worldPos.xyz;
    gl_Position = mul(u_lightMVP, worldPos);
}
