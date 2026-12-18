// The first level of a view's depth pyramid (renderer/src/depth_pyramid.h):
// the depth's size rounded down to a power of two each way, each texel
// holding the farthest depth of every scene depth texel it overlaps, so a
// box nearer than a pyramid texel lies in front of everything drawn there.
// A level texel spans between one and two depth texels each way, and
// reads each depth texel any part of it covers. Every later level then
// halves exactly, which is the device's own mip chain. Depth is the
// device's: larger is farther.
//
// s_depth (unit 0): the scene depth. u_pyramidDst (unit 1): level 0.
// u_pyramidSize: x, y the depth's size; z, w the level's.

#include <bgfx_compute.sh>

SAMPLER2D(s_depth, 0);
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
	// The depth texels from the one holding the texel's start to the one
	// holding its end, in integers so no texel is lost to rounding.
	ivec2 first = (dst * srcSize) / dstSize;
	ivec2 last = min(((dst + ivec2(1, 1)) * srcSize + dstSize - ivec2(1, 1)) / dstSize - ivec2(1, 1),
	                 srcSize - ivec2(1, 1));
	float farthest = 0.0;
	for (int y = first.y; y <= last.y; ++y) {
		for (int x = first.x; x <= last.x; ++x) {
			farthest = max(farthest, texelFetch(s_depth, ivec2(x, y), 0).x);
		}
	}
	imageStore(u_pyramidDst, dst, vec4(farthest, 0.0, 0.0, 0.0));
}
