$input a_position, a_texcoord0
$output v_velocityCurrent, v_velocityPrevious, v_texcoord0

// MASKED velocity pass vertex stage: velocity.vs.sc, plus the texture
// coordinate the fragment stage tests the material's opacity mask at.
// Separate source because shaderc cannot guard $input lines.

#include <bgfx_shader.sh>
#include "velocity_vertex.sh"

void main() {
    vec4 local = vec4(a_position, 1.0);
    vec4 world = velocity_world(uModel, local, a_position.y, u_velocityTime.x);
    vec4 previous = velocity_world(u_velocityPreviousModel, local, a_position.y,
                                   u_velocityTime.y);
    gl_Position = mul(uProjection, mul(uView, world));
    v_velocityCurrent = mul(u_velocityViewProjection, world);
    v_velocityPrevious = mul(u_velocityPreviousViewProjection, previous);
    v_texcoord0 = a_texcoord0;
}
