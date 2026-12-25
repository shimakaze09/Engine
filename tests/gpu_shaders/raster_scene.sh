// The two scenes of the small-triangle probe (small_triangles_gpu_test.cpp).
// The compute stage that rasterizes them, the vertex stage that hands them to
// the hardware and the test's reference build each corner from its indices
// with the same integer arithmetic, so none of them can hold a triangle that
// another has rounded differently. Positions are in 1/256 of a pixel, x to the
// right and y down, and each triangle's corners go clockwise on screen.

#ifndef RASTER_SCENE_SH
#define RASTER_SCENE_SH

/// Pixels along a side of the square picture.
#define RASTER_SIDE 256
/// Cells along a side of the surface, two triangles each.
#define RASTER_CELLS 84u

/// 32 bits that look random and depend on `value` alone (PCG's output step).
uint raster_hash(uint value)
{
	uint state = value * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

/// Vertex `at` of the surface: a grid of 3 pixels, each vertex moved by less
/// than a quarter of that so that no triangle turns over, but one in four
/// left on a pixel's centre, where an edge or a corner decides who owns it.
ivec2 surface_vertex(uvec2 at)
{
	uint random = raster_hash(at.y * (RASTER_CELLS + 1u) + at.x);
	ivec2 moved = ivec2(0, 0);
	if ((random & 3u) != 0u)
	{
		moved = ivec2(int((random >> 2u) % 353u) - 176,
			int((random >> 12u) % 353u) - 176);
	}
	return ivec2(int(at.x), int(at.y)) * 768 + ivec2(640, 640) + moved;
}

/// Corner `corner` of triangle `index` of the surface, at one depth.
ivec3 surface_corner(uint index, uint corner)
{
	uint cell = index >> 1u;
	uvec2 at = uvec2((corner == 1u) ? 1u : 0u, (corner == 2u) ? 1u : 0u);
	if ((index & 1u) != 0u)
	{
		at = uvec2(1u, 1u) - at;
	}
	at += uvec2(cell % RASTER_CELLS, cell / RASTER_CELLS);
	ivec2 position = surface_vertex(at);
	return ivec3(position.x, position.y, 32768);
}

/// Corner `corner` of triangle `index` of the pile as it falls, clockwise or
/// not: somewhere in a box of 12 pixels, at a depth of its own in 1/65536.
/// Eight triangles share a box: neighbours in a group of 64 threads, the same
/// two in the next group, and those four again 64 groups on. So threads that
/// run together fight over the same pixels, however a device deals out groups.
ivec3 pile_point(uint index, uint corner)
{
	uint box = ((index >> 1u) & 31u) + (((index >> 7u) & 31u) * 32u)
		+ ((index >> 13u) * 1024u);
	uint place = raster_hash(box * 4u);
	uint shape = raster_hash(index * 4u + corner + 1u);
	return ivec3(int((place & 65535u) % 62464u + (shape & 1023u) * 3u),
		int((place >> 16u) % 62464u + ((shape >> 10u) & 1023u) * 3u),
		int((shape >> 20u) * 16u + 1u));
}

/// Twice the signed area of a, b, p: positive for p on the inner side of the
/// edge from a to b.
int raster_edge(ivec2 a, ivec2 b, ivec2 p)
{
	return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

ivec3 pile_corner(uint index, uint corner)
{
	ivec3 a = pile_point(index, 0u);
	ivec3 b = pile_point(index, 1u);
	ivec3 c = pile_point(index, 2u);
	bool turned = raster_edge(a.xy, b.xy, c.xy) < 0;
	if (corner == 0u)
	{
		return a;
	}
	if ((corner == 1u) != turned)
	{
		return b;
	}
	return c;
}

/// Corner `corner` of triangle `index` of scene 0, the surface, or 1, the
/// pile: its position, and its depth in 1/65536, more being nearer.
ivec3 raster_corner(uint scene, uint index, uint corner)
{
	if (scene == 0u)
	{
		return surface_corner(index, corner);
	}
	return pile_corner(index, corner);
}

#endif // RASTER_SCENE_SH
