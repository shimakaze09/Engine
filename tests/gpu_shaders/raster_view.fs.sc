// Small-triangle probe, the picture: the triangle each pixel holds, one more
// than its index in the red and green bytes, or black for none.

#include <bgfx_compute.sh>
#include "raster_scene.sh"

BUFFER_RO(u_pixels, uint, 0);

void main() {
    uvec2 texel = uvec2(gl_FragCoord.xy);
    uint shown = u_pixels[uint(RASTER_SIDE * RASTER_SIDE) +
                          texel.y * uint(RASTER_SIDE) + texel.x];
    gl_FragColor = vec4(float(shown & 255u) / 255.0, float(shown >> 8u) / 255.0,
                        0.0, 1.0);
}
