// One level of a view's depth pyramid from the level above it
// (renderer/src/depth_pyramid.h): each texel holds the farthest depth of
// the two by two texels above it, as depth_pyramid_seed.cs.sc does from
// the scene depth. The levels are powers of two, so a level is half the
// one above, but for a side already 1 texel, which stays 1.
//
// u_pyramidSrc (unit 0): the level above. u_pyramidDst (unit 1): this
// level. u_pyramidSize: x, y the level above's size; z, w this level's.

#include <bgfx_compute.sh>

IMAGE2D_RO(u_pyramidSrc, r32f, 0);
IMAGE2D_WO(u_pyramidDst, r32f, 1);

uniform vec4 u_pyramidSize;

NUM_THREADS(8, 8, 1)
void main()
{
	ivec2 dst = ivec2(gl_GlobalInvocationID.xy);
	ivec2 dstSize = ivec2(u_pyramidSize.zw);
	if (dst.x >= dstSize.x || dst.y >= dstSize.y) {
		return;
	}
	ivec2 srcSize = ivec2(u_pyramidSize.xy);
	ivec2 base = dst * 2;
	ivec2 last = min(base + ivec2(1, 1), srcSize - ivec2(1, 1));
	float farthest = 0.0;
	for (int y = base.y; y <= last.y; ++y) {
		for (int x = base.x; x <= last.x; ++x) {
			farthest = max(farthest, imageLoad(u_pyramidSrc, ivec2(x, y)).x);
		}
	}
	imageStore(u_pyramidDst, dst, vec4(farthest, 0.0, 0.0, 0.0));
}
