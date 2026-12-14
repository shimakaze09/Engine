// Indirect draw probe: writes two indexed draws' arguments into the
// IndirectArgs buffer at unit 0, each over its own six indices, a quad:
// draw 0 the left quad's from index 0, draw 1 the right quad's from index
// 6. Each draw's instance count is u_visible's x or y, so a test turns a
// draw off as a culling pass would, by writing it no instances.

#include <bgfx_compute.sh>

BUFFER_WO(drawArgs, uvec4, 0);

uniform vec4 u_visible;

NUM_THREADS(1, 1, 1)
void main()
{
	// Each draw: index count, instance count, first index and base vertex,
	// then the first instance (render_device.h's kIndirectDrawElements).
	drawArgs[0] = uvec4(6u, uint(u_visible.x), 0u, 0u);
	drawArgs[1] = uvec4(0u, 0u, 0u, 0u);
	drawArgs[2] = uvec4(6u, uint(u_visible.y), 6u, 0u);
	drawArgs[3] = uvec4(0u, 0u, 0u, 0u);
}
