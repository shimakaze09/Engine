$input a_position, a_texcoord0
$output v_texcoord0

// Overlay pass vertex stage: a draw on one of its view's overlay layers,
// placed by the view's unjittered view-projection, so it holds still over
// an image temporal AA resolved.

#include <bgfx_shader.sh>

uniform mat4 u_overlayModelViewProjection;

void main() {
    v_texcoord0 = a_texcoord0;
    gl_Position = mul(u_overlayModelViewProjection, vec4(a_position, 1.0));
}
