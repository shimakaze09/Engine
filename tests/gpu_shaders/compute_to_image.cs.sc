// Compute contract probe, second pass: copies the 256-element storage
// buffer at unit 0 into the 16x16 storage image at unit 1, element
// y * 16 + x to texel (x, y), so a draw that samples the image shows
// what the first pass and the buffer's updates left in the buffer.

#include <bgfx_compute.sh>

BUFFER_RO(sourceData, vec4, 0);
IMAGE2D_WO(targetImage, rgba8, 1);

NUM_THREADS(8, 8, 1)
void main()
{
	ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
	uint index = uint(texel.y) * 16u + uint(texel.x);
	imageStore(targetImage, texel, sourceData[index]);
}
