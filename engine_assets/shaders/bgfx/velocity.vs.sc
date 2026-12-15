$input a_position
$output v_velocityCurrent, v_velocityPrevious

// Velocity pass vertex stage: rasterizes a draw that moved since its
// view's previous frame where the scene pass drew it (the G-buffer's
// uModel, uView and jittered uProjection, and the scene's sway), and
// hands the fragment stage the vertex in this frame's and the previous
// frame's unjittered clip space (velocity_vertex.sh).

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
}
