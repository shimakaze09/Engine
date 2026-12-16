// The layout of a GPU instance set's instance lists in its GpuWords
// buffer (renderer/src/instance_cull.h): one counter word per view that
// culls the set, rounded up to whole elements, then each view's list of
// up to the set's capacity instance indices, in view order. Every value
// arrives as a float a uint holds whole; the base is formed in integers,
// so it stays exact past 2^24.
//
// u_instanceList: x the view, y the set's capacity, z the counter words.

uint instance_list_counter(vec4 list)
{
	return uint(list.x);
}

uint instance_list_base(vec4 list)
{
	return uint(list.z) + uint(list.x) * uint(list.y);
}
