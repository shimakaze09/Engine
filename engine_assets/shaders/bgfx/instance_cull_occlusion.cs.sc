// GPU instance culling against a view's frustum and then the depth
// pyramid of what the view drew last frame: the dispatch instance_cull.sh
// describes, dropping too each instance instance_occlusion.sh finds behind
// that depth.

#include <bgfx_compute.sh>
#define INSTANCE_CULL_OCCLUSION 1
#include "instance_cull.sh"
