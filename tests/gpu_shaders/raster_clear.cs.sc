// Small-triangle probe, first dispatch: empties the picture in the GpuWords
// buffer at unit 0, a depth and then a triangle for each pixel, both 0 where
// nothing is drawn.

#include <bgfx_compute.sh>

BUFFER_RW(u_pixels, uint, 0);

NUM_THREADS(64, 1, 1)
void main()
{
	u_pixels[gl_GlobalInvocationID.x] = 0u;
}
