$input a_position, i_data0, i_data1, i_data2, i_data3

// Instanced shadow depth vertex stage: a GPU instance set's casters, each
// instance's model columns in i_data0..3 (the set's Instances buffer), so
// u_lightMVP is the light's view-projection alone. Shares
// shadow_depth.fs.sc; separate source because shaderc cannot guard $input
// lines.

#include <bgfx_shader.sh>

uniform mat4 u_lightMVP;

void main() {
    mat4 model = mtxFromCols(i_data0, i_data1, i_data2, i_data3);
    gl_Position = mul(u_lightMVP, mul(model, vec4(a_position, 1.0)));
}
