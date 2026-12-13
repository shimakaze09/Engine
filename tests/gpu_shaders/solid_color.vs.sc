$input a_position

// Device-state probe vertex stage: places the vertices exactly where the
// buffer puts them, in normalized device coordinates, so a triangle's
// on-screen winding is the order the buffer lists its corners in.

#include <bgfx_shader.sh>

void main() {
    gl_Position = vec4(a_position.xy, 0.0, 1.0);
}
