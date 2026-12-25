// Small-triangle probe, the rasterizer: an invocation takes one triangle and
// visits the pixels of its box. It runs twice over the scene. The first run
// leaves each pixel the greatest depth any triangle has there; the second
// leaves it the triangle that has that depth, the last by index where two do.
// Each run needs nothing but a 32-bit atomic maximum: writing a depth and its
// triangle at once, which a single run would have to, takes a 64-bit one.
//
// Both runs are this one program, so that a pixel's depth comes from the same
// instructions in both and the second finds exactly the bits the first left.
//
// u_raster.x: the scene (raster_scene.sh). u_raster.y: 0 for the run that
// writes depths, 1 for the one that writes triangles. u_raster.z: how many
// triangles the scene has. u_raster.w: how many to rasterize, starting over
// after the last, which changes nothing in the picture but gives a timer more
// to measure.

#include <bgfx_compute.sh>
#include "raster_scene.sh"

BUFFER_RW(u_pixels, uint, 0);

uniform vec4 u_raster;

/// 0 when a pixel whose centre lies on the edge from a to b is inside the
/// triangle, and -1 when it is its neighbour's: a top or a left edge keeps
/// it, the rule Direct3D rasterizes by.
int raster_edge_bias(ivec2 a, ivec2 b)
{
	ivec2 along = b - a;
	bool keeps = (along.y < 0) || ((along.y == 0) && (along.x > 0));
	return keeps ? 0 : -1;
}

NUM_THREADS(64, 1, 1)
void main()
{
	if (gl_GlobalInvocationID.x >= uint(u_raster.w))
	{
		return;
	}
	uint index = gl_GlobalInvocationID.x % uint(u_raster.z);
	uint scene = uint(u_raster.x);
	ivec3 a = raster_corner(scene, index, 0u);
	ivec3 b = raster_corner(scene, index, 1u);
	ivec3 c = raster_corner(scene, index, 2u);
	int area = raster_edge(a.xy, b.xy, c.xy);
	if (area <= 0)
	{
		return;
	}
	ivec3 bias = ivec3(raster_edge_bias(b.xy, c.xy),
		raster_edge_bias(c.xy, a.xy), raster_edge_bias(a.xy, b.xy));
	// The first and last pixel whose centre the box holds, on each axis.
	ivec2 low = min(a.xy, min(b.xy, c.xy));
	ivec2 high = max(a.xy, max(b.xy, c.xy));
	int firstX = max((low.x + 127) >> 8, 0);
	int firstY = max((low.y + 127) >> 8, 0);
	int lastX = min((high.x - 128) >> 8, RASTER_SIDE - 1);
	int lastY = min((high.y - 128) >> 8, RASTER_SIDE - 1);
	vec3 depths = vec3(float(a.z), float(b.z), float(c.z)) / 65536.0;

	for (int y = firstY; y <= lastY; ++y)
	{
		for (int x = firstX; x <= lastX; ++x)
		{
			ivec2 centre = ivec2(x * 256 + 128, y * 256 + 128);
			int insideA = raster_edge(b.xy, c.xy, centre);
			int insideB = raster_edge(c.xy, a.xy, centre);
			int insideC = raster_edge(a.xy, b.xy, centre);
			if ((insideA + bias.x < 0) || (insideB + bias.y < 0) ||
				(insideC + bias.z < 0))
			{
				continue;
			}
			vec3 shares = vec3(float(insideA), float(insideB), float(insideC));
			uint depth = floatBitsToUint(dot(shares, depths) / float(area));
			uint at = uint(y * RASTER_SIDE + x);
			if (u_raster.y < 0.5)
			{
				atomicMax(u_pixels[at], depth);
			}
			else if (u_pixels[at] == depth)
			{
				atomicMax(u_pixels[uint(RASTER_SIDE * RASTER_SIDE) + at], index + 1u);
			}
		}
	}
}
