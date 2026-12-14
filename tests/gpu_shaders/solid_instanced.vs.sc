$input a_position, i_data0, i_data1, i_data2, i_data3, i_data4

// Instanced probe vertex stage: places each instance of a quad by its
// model's columns (i_data0..3) in normalized device coordinates and
// scales its height by its parameters' x (i_data4), so a stream read at
// the wrong stride or offset moves or reshapes what it draws.

#include <bgfx_shader.sh>

void main() {
    mat4 model = mtxFromCols(i_data0, i_data1, i_data2, i_data3);
    vec4 placed = mul(model, vec4(a_position.x, a_position.y * i_data4.x,
                                  0.0, 1.0));
    gl_Position = vec4(placed.xy, 0.0, 1.0);
}
