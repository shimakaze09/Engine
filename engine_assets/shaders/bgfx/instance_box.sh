// The world-space box of one instance of a GPU instance set: the mesh's
// local bounds (centre and half extents) under the instance's model,
// given by its first three columns and its translation, as
// math::transform_aabb gives it. Shared by the culling dispatches
// (instance_cull.sh, instance_reveal.cs.sc).

void instance_world_box(vec3 c0, vec3 c1, vec3 c2, vec3 c3, vec3 localCentre,
                        vec3 localHalf, out vec3 centre, out vec3 extents)
{
	centre = c0 * localCentre.x + c1 * localCentre.y + c2 * localCentre.z + c3;
	extents = abs(c0) * localHalf.x + abs(c1) * localHalf.y + abs(c2) * localHalf.z;
}
