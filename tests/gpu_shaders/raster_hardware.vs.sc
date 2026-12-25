$input a_position
$output v_color0

// Small-triangle probe, the hardware's turn: places corner a_position.y of
// the surface's triangle a_position.x where raster_triangles.cs.sc finds it,
// and hands it the colour raster_view.fs.sc gives that triangle. A position
// in 1/256 of a pixel of a 256-pixel viewport is a normalized device
// coordinate a float holds exactly.

#include <bgfx_shader.sh>
#include "raster_scene.sh"

void main() {
    uint index = uint(a_position.x);
    ivec3 corner = raster_corner(0u, index, uint(a_position.y));
    vec2 ndc = vec2(float(corner.x), float(corner.y)) / 32768.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.5, 1.0);
    uint shown = index + 1u;
    v_color0 = vec4(float(shown & 255u) / 255.0, float(shown >> 8u) / 255.0,
                    0.0, 1.0);
}
