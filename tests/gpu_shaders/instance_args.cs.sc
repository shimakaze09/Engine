// Instance culling probe: one thread per instance of the Instances buffer
// at unit 0 reads the instance's translation (its model's fourth column,
// render_device.h's kInstanceElements per instance) and writes its draw
// into the IndirectArgs buffer at unit 1: the quad's six indices, one
// instance or none, and itself as the draw's first instance. An instance
// whose translation x lies within 0.1 of u_cull.x is culled; u_cull.y is
// the instance count.

#include <bgfx_compute.sh>

BUFFER_RO(instances, vec4, 0);
BUFFER_WO(drawArgs, uvec4, 1);

uniform vec4 u_cull;

NUM_THREADS(64, 1, 1)
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= uint(u_cull.y)) {
		return;
	}
	vec4 translation = instances[i * 5u + 3u];
	uint visible = (abs(translation.x - u_cull.x) > 0.1) ? 1u : 0u;
	drawArgs[i * 2u] = uvec4(6u, visible, 0u, 0u);
	drawArgs[i * 2u + 1u] = uvec4(i, 0u, 0u, 0u);
}
