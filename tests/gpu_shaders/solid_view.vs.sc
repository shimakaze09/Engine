$input a_position, i_data0, i_data1, i_data2, i_data3

// Instanced world-space probe vertex stage: places each instance of a
// mesh by its model's columns (i_data0..3) and projects it through
// u_viewProjection, so instances culled on the GPU can be drawn into a
// view and compared pixel for pixel with the same instances chosen on
// the CPU.

#include <bgfx_shader.sh>

uniform mat4 u_viewProjection;

void main() {
    mat4 model = mtxFromCols(i_data0, i_data1, i_data2, i_data3);
    gl_Position = mul(u_viewProjection, mul(model, vec4(a_position, 1.0)));
}
