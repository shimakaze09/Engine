// Device-state probe fragment stage: writes u_color, alpha included, so
// what a blend, stencil or cull state leaves in the target is a known
// function of this colour and of what the target already held.

#include <bgfx_shader.sh>

uniform vec4 u_color;

void main() {
    gl_FragColor = u_color;
}
