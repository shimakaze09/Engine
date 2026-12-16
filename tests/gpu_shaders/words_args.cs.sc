// Words probe, third pass: writes one indexed draw of the quad's six
// indices into the IndirectArgs buffer at unit 1, with as many instances
// as the counter (word 0 of the GpuWords buffer at unit 0) says the list
// holds, never past the 256 slots the list has room for: a counter no
// clear reset draws a wrong list rather than reading past the buffer.

#include <bgfx_compute.sh>

BUFFER_RO(words, uint, 0);
BUFFER_WO(drawArgs, uvec4, 1);

NUM_THREADS(1, 1, 1)
void main()
{
	// Index count, instance count, first index and base vertex, then the
	// first instance (render_device.h's kIndirectDrawElements).
	drawArgs[0] = uvec4(6u, min(words[0], 256u), 0u, 0u);
	drawArgs[1] = uvec4(0u, 0u, 0u, 0u);
}
