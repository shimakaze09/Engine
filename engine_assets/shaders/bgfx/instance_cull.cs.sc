// GPU instance culling against a view's frustum: the dispatch
// instance_cull.sh describes, keeping every instance whose box reaches
// inside the frustum.

#include <bgfx_compute.sh>
#include "instance_cull.sh"
