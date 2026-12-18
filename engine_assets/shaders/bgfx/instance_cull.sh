// The body of the GPU instance culling dispatch, which
// instance_cull.cs.sc runs against a view's frustum and
// instance_cull_occlusion.cs.sc against its frustum and then its depth
// pyramid (instance_occlusion.sh), appending an instance inside the
// frustum but behind the depth to a second list, the occluded view's, for
// instance_reveal.cs.sc to test again: one thread per instance of the
// Instances buffer at unit 0 (render_device.h's kInstanceElements vec4s
// each, the model's columns first) tests the instance's world-space bounds
// and appends each instance it keeps to the view's list in the GpuWords
// buffer at unit 1 (instance_list.sh), taking its slot from the view's
// counter with an atomic add. An instance is kept when any of its box lies
// inside every plane and dropped when the box lies wholly behind one:
// math::frustum_excludes_box's test, on the box math::transform_aabb gives
// the mesh's local bounds under the instance's model.
// instance_list_args.cs.sc then turns the counter into the view's draw.
//
// u_cullPlanes: the frustum's planes, normal in .xyz and offset in .w, as
// math::Frustum holds them. u_cullCenter.xyz and u_cullExtents.xyz: the
// mesh's local bounds. u_cullDraw.w: the instance count. u_instanceList:
// the view's list, as instance_list.sh reads it. u_occludedList: the
// occluded view's list (the occluding variant only).

#include "instance_list.sh"
#include "instance_box.sh"

BUFFER_RO(instances, vec4, 0);
BUFFER_RW(words, uint, 1);

uniform vec4 u_cullPlanes[6];
uniform vec4 u_cullCenter;
uniform vec4 u_cullExtents;
uniform vec4 u_cullDraw;
uniform vec4 u_instanceList;

#ifdef INSTANCE_CULL_OCCLUSION
uniform vec4 u_occludedList;
#include "instance_occlusion.sh"
#endif

NUM_THREADS(64, 1, 1)
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= uint(u_cullDraw.w)) {
		return;
	}
	uint at = i * 5u;
	vec3 centre;
	vec3 extents;
	instance_world_box(instances[at].xyz, instances[at + 1u].xyz,
	                   instances[at + 2u].xyz, instances[at + 3u].xyz,
	                   u_cullCenter.xyz, u_cullExtents.xyz, centre, extents);
	bool visible = true;
	for (int p = 0; p < 6; ++p) {
		vec4 plane = u_cullPlanes[p];
		// The box's corner furthest along the normal.
		vec3 corner = centre + sign(plane.xyz) * extents;
		if (dot(plane.xyz, corner) + plane.w < 0.0) {
			visible = false;
		}
	}
#ifdef INSTANCE_CULL_OCCLUSION
	if (visible && instance_occluded(centre, extents)) {
		visible = false;
		uint hidden;
		atomicFetchAndAdd(words[instance_list_counter(u_occludedList)], 1u, hidden);
		words[instance_list_base(u_occludedList) + hidden] = i;
	}
#endif
	if (visible) {
		uint slot;
		atomicFetchAndAdd(words[instance_list_counter(u_instanceList)], 1u, slot);
		words[instance_list_base(u_instanceList) + slot] = i;
	}
}
