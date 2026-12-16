// Zeroes a new GPU instance set's counters (instance_list.sh), the first
// u_instanceList.z words of the GpuWords buffer at unit 0, whose words are
// undefined until a dispatch writes them. instance_list_args.cs.sc keeps
// them zero between frames.

#include <bgfx_compute.sh>

BUFFER_RW(words, uint, 0);

uniform vec4 u_instanceList;

NUM_THREADS(64, 1, 1)
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i < uint(u_instanceList.z)) {
		words[i] = 0u;
	}
}
