// GPU instance culling: one thread per instance of the Instances buffer
// at unit 0 (render_device.h's kInstanceElements vec4s each, the model's
// columns first) tests the instance's world-space bounds against the six
// planes of a view's frustum, and writes its own indexed draw into the
// IndirectArgs buffer at unit 1, at the view's first draw plus its own
// index: the mesh section's run of indices, one
// instance when any of the box lies inside every plane and none when it
// lies wholly behind one, and itself as the draw's first instance. The
// test is math::frustum_excludes_box's, on the box math::transform_aabb
// gives the mesh's local bounds under the instance's model.
//
// u_cullPlanes: the frustum's planes, normal in .xyz and offset in .w, as
// math::Frustum holds them. u_cullCenter.xyz and u_cullExtents.xyz: the
// mesh's local bounds; u_cullCenter.w: the view's first draw, as a float a
// uint holds whole. u_cullDraw: the section's index count, first index
// and base vertex, then the instance count, as floats a uint holds whole.

#include <bgfx_compute.sh>

BUFFER_RO(instances, vec4, 0);
BUFFER_WO(drawArgs, uvec4, 1);

uniform vec4 u_cullPlanes[6];
uniform vec4 u_cullCenter;
uniform vec4 u_cullExtents;
uniform vec4 u_cullDraw;

NUM_THREADS(64, 1, 1)
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= uint(u_cullDraw.w)) {
		return;
	}
	uint at = i * 5u;
	vec3 c0 = instances[at].xyz;
	vec3 c1 = instances[at + 1u].xyz;
	vec3 c2 = instances[at + 2u].xyz;
	vec3 c3 = instances[at + 3u].xyz;
	vec3 local = u_cullCenter.xyz;
	vec3 halfLocal = u_cullExtents.xyz;
	vec3 centre = c0 * local.x + c1 * local.y + c2 * local.z + c3;
	vec3 extents = abs(c0) * halfLocal.x + abs(c1) * halfLocal.y + abs(c2) * halfLocal.z;
	uint visible = 1u;
	for (int p = 0; p < 6; ++p) {
		vec4 plane = u_cullPlanes[p];
		// The box's corner furthest along the normal.
		vec3 corner = centre + sign(plane.xyz) * extents;
		if (dot(plane.xyz, corner) + plane.w < 0.0) {
			visible = 0u;
		}
	}
	uint slot = (uint(u_cullCenter.w) + i) * 2u;
	drawArgs[slot] = uvec4(uint(u_cullDraw.x), visible, uint(u_cullDraw.y),
	                       uint(u_cullDraw.z));
	drawArgs[slot + 1u] = uvec4(i, 0u, 0u, 0u);
}
