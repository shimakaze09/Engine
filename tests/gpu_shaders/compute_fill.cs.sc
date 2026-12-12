// Compute contract probe, first pass: fills the GPU-written storage
// buffer at unit 0. Elements [0, u_fill.x) get a pattern whose every
// channel is a whole 8-bit level; the rest copy the CPU-written buffer at
// unit 1, so a test reading the result back sees both what this dispatch
// computed and what the CPU uploaded.

#include <bgfx_compute.sh>

BUFFER_RW(fillData, vec4, 0);
BUFFER_RO(sourceData, vec4, 1);

uniform vec4 u_fill;

NUM_THREADS(64, 1, 1)
void main()
{
	uint index = gl_GlobalInvocationID.x;
	if (index < uint(u_fill.x))
	{
		float column = float(index % 16u);
		float row = float(index / 16u);
		fillData[index] = vec4(column * 16.0 / 255.0, row * 16.0 / 255.0,
			u_fill.y, 1.0);
	}
	else
	{
		fillData[index] = sourceData[index];
	}
}
