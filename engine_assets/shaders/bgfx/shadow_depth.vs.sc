$input a_position

// Shadow depth vertex stage: u_lightMVP already contains the model matrix
// (light VP x model on the CPU). Its variants are sources of their own.

#include <bgfx_shader.sh>

uniform mat4 u_lightMVP;

void main() {
    gl_Position = mul(u_lightMVP, vec4(a_position, 1.0));
}
