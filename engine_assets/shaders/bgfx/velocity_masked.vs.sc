$input a_position, a_texcoord0
$output v_velocityCurrent, v_velocityPrevious, v_texcoord0

// MASKED velocity pass vertex stage: velocity.vs.sc, plus the texture
// coordinate the fragment stage tests the material's opacity mask at.
// Separate source because shaderc cannot guard $input lines.
//
// As velocity.vs.sc: rasterizes a draw that moved since its
// view's previous frame where the scene pass drew it (the G-buffer's
// uModel, uView and jittered uProjection), and hands the fragment stage
// the vertex in this frame's and the previous frame's unjittered clip
// space, the previous one through the draw's previous model matrix.

#include <bgfx_shader.sh>

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;
// This frame's unjittered view-projection times the model matrix.
uniform mat4 u_velocityCurrent;
// The previous frame's unjittered view-projection times the draw's
// previous model matrix.
uniform mat4 u_velocityPrevious;

void main() {
    vec4 local = vec4(a_position, 1.0);
    gl_Position = mul(uProjection, mul(uView, mul(uModel, local)));
    v_velocityCurrent = mul(u_velocityCurrent, local);
    v_velocityPrevious = mul(u_velocityPrevious, local);
    v_texcoord0 = a_texcoord0;
}
