$input a_position

// Decal vertex stage: the decal pass's unit box, [-0.5, 0.5] on each
// axis, placed by uDecalBoxToWorld. The fragment stage finds the surface
// behind each covered pixel; the box only bounds where it looks.

#include <bgfx_shader.sh>

uniform mat4 uDecalViewProjection;
uniform mat4 uDecalBoxToWorld;

void main() {
    vec4 world = mul(uDecalBoxToWorld, vec4(a_position, 1.0));
    gl_Position = mul(uDecalViewProjection, world);
}
