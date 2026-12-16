// Words probe, second pass: each of 256 invocations whose index is a
// multiple of u_append.x takes the next slot from the counter (word 0 of
// the GpuWords buffer at unit 0) with an atomic add and writes its index
// there, at word 1 + slot. The slots' order varies from run to run; the
// set of indices they hold does not.

#include <bgfx_compute.sh>

BUFFER_RW(words, uint, 0);

uniform vec4 u_append;

NUM_THREADS(64, 1, 1)
void main()
{
	uint index = gl_GlobalInvocationID.x;
	if ((index % uint(u_append.x)) == 0u)
	{
		uint slot;
		atomicFetchAndAdd(words[0], 1u, slot);
		words[1u + slot] = index;
	}
}
