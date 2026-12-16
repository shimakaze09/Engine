// Turns a view's instance list (instance_list.sh, in the GpuWords buffer
// at unit 0) into the view's indexed draw in the IndirectArgs buffer at
// unit 1, draw u_instanceList.x: the mesh section's run of indices, as
// many instances as the counter says the list holds (never past the set's
// capacity), drawn from instance 0, the list's first slot. Then zeroes
// the counter, so the view's next cull appends to an empty list.
//
// u_cullDraw: the section's index count, first index and base vertex, as
// floats a uint holds whole.

#include <bgfx_compute.sh>
#include "instance_list.sh"

BUFFER_RW(words, uint, 0);
BUFFER_WO(drawArgs, uvec4, 1);

uniform vec4 u_cullDraw;
uniform vec4 u_instanceList;

NUM_THREADS(1, 1, 1)
void main()
{
	uint counter = instance_list_counter(u_instanceList);
	uint draw = counter * 2u;
	// Index count, instance count, first index and base vertex, then the
	// first instance (render_device.h's kIndirectDrawElements).
	drawArgs[draw] = uvec4(uint(u_cullDraw.x),
	                       min(words[counter], uint(u_instanceList.y)),
	                       uint(u_cullDraw.y), uint(u_cullDraw.z));
	drawArgs[draw + 1u] = uvec4(0u, 0u, 0u, 0u);
	words[counter] = 0u;
}
