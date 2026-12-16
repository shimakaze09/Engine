$input a_position

// Shadow depth vertex stage of a GPU instance set's casters: each draw
// instance is the set instance the view's list names (instance_list_fetch.sh),
// so u_lightMVP is the light's view-projection alone. Shares
// shadow_depth.fs.sc; separate source because shaderc cannot guard $input
// lines.

// bgfx_compute.sh, which includes bgfx_shader.sh, declares the buffer
// macros the list is read with.
#include <bgfx_compute.sh>
#include "instance_list_fetch.sh"

uniform mat4 u_lightMVP;

void main() {
    mat4 model = listed_instance_model(listed_instance(uint(gl_InstanceID)));
    gl_Position = mul(u_lightMVP, mul(model, vec4(a_position, 1.0)));
}
