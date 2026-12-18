// The second phase of GPU instance occlusion culling: after the view's
// first phase has drawn and its depth pyramid has been rebuilt from that
// depth (renderer/src/depth_pyramid.h), each instance the first phase
// found inside the frustum but behind last frame's depth (the occluded
// view's list, instance_cull.sh) is tested again against this frame's
// pyramid (instance_occlusion.sh, through this frame's view-projection),
// and each one no longer hidden is appended to the revealed view's list
// for instance_list_args.cs.sc to turn into a draw. So an instance last
// frame hid but this frame shows is drawn this frame, not the next. One
// thread per slot of the occluded list, up to the set's capacity; a
// thread past the list's count does nothing.
//
// Unit 0: the set's Instances buffer. Unit 1: its GpuWords lists.
// u_cullCenter.xyz and u_cullExtents.xyz: the mesh's local bounds.
// u_instanceList: the revealed view's list. u_occludedList: the occluded
// view's list. The pyramid's parameters: instance_occlusion.sh.

#include <bgfx_compute.sh>
#include "instance_list.sh"
#include "instance_box.sh"

BUFFER_RO(instances, vec4, 0);
BUFFER_RW(words, uint, 1);

uniform vec4 u_cullCenter;
uniform vec4 u_cullExtents;
uniform vec4 u_instanceList;
uniform vec4 u_occludedList;

#include "instance_occlusion.sh"

NUM_THREADS(64, 1, 1)
void main()
{
	uint slot = gl_GlobalInvocationID.x;
	if (slot >= words[instance_list_counter(u_occludedList)]) {
		return;
	}
	uint i = words[instance_list_base(u_occludedList) + slot];
	uint at = i * 5u;
	vec3 centre;
	vec3 extents;
	instance_world_box(instances[at].xyz, instances[at + 1u].xyz,
	                   instances[at + 2u].xyz, instances[at + 3u].xyz,
	                   u_cullCenter.xyz, u_cullExtents.xyz, centre, extents);
	if (!instance_occluded(centre, extents)) {
		uint kept;
		atomicFetchAndAdd(words[instance_list_counter(u_instanceList)], 1u, kept);
		words[instance_list_base(u_instanceList) + kept] = i;
	}
}
