$input a_position

// Words probe vertex stage: instance i reads the index the list holds at
// word 1 + i of the GpuWords buffer at unit 0 and places the quad on the
// texel of a 16x16 viewport that index names, row by row, so the lit
// texels show the set of indices the list holds.

// bgfx_compute.sh, which includes bgfx_shader.sh, declares the buffer
// macros a draw stage reads storage with.
#include <bgfx_compute.sh>

BUFFER_RO(words, uint, 0);

void main() {
    uint index = words[1u + uint(gl_InstanceID)];
    vec2 texel = vec2(float(index % 16u), float(index / 16u));
    vec2 ndc = (texel + a_position.xy) * (2.0 / 16.0) - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
