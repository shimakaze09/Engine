$input v_color0

// Small-triangle probe, the hardware's turn: writes the triangle's colour.

#include <bgfx_shader.sh>

void main() {
    gl_FragColor = v_color0;
}
