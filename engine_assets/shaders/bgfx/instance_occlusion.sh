// The occlusion test of instance_cull_occlusion.cs.sc: whether an
// instance's world box lies wholly behind the depth a view drew, read from
// that view's depth pyramid (renderer/src/depth_pyramid.h): power-of-two
// levels, each texel holding the farthest depth beneath it, level 0
// spanning the whole view. The box's corners are projected through the
// view-projection the pyramid was drawn with; the screen rectangle they
// span, widened by a level 0 texel each way (wider than a depth texel)
// for the sub-pixel jitter of temporal AA, is read at the finest level
// where it covers at most two texels each way, four samples holding every
// depth beneath it. The box
// is behind that depth when its nearest corner is farther than the
// farthest sample. A box reaching behind the camera or past the edge of
// the pyramid's view is never occluded: what lay off screen last frame
// was not drawn into the depth.
//
// s_depthPyramid (unit 2): the pyramid, read texel by texel.
// u_cullViewProj: the view-projection the pyramid's depth was drawn with.
// u_cullDepth: x, y the pyramid's level 0 size in texels; z its levels,
// the last 1 x 1. u_cullClip: x 1 when clip depth runs 0 to 1, else -1 to
// 1; y 1 when texture rows run bottom up.

SAMPLER2D(s_depthPyramid, 2);

uniform mat4 u_cullViewProj;
uniform vec4 u_cullDepth;
uniform vec4 u_cullClip;

bool instance_occluded(vec3 centre, vec3 extents)
{
	vec2 lo = vec2(1.0e30, 1.0e30);
	vec2 hi = vec2(-1.0e30, -1.0e30);
	float nearest = 1.0e30;
	for (int c = 0; c < 8; ++c) {
		vec3 side = vec3((c & 1) != 0 ? 1.0 : -1.0,
		                 (c & 2) != 0 ? 1.0 : -1.0,
		                 (c & 4) != 0 ? 1.0 : -1.0);
		vec4 clip = mul(u_cullViewProj, vec4(centre + side * extents, 1.0));
		if (clip.w <= 0.0) {
			return false;
		}
		vec3 ndc = clip.xyz / clip.w;
		vec2 uv = ndc.xy * 0.5 + vec2(0.5, 0.5);
		uv.y = (u_cullClip.y > 0.5) ? uv.y : 1.0 - uv.y;
		lo = min(lo, uv);
		hi = max(hi, uv);
		nearest = min(nearest, (u_cullClip.x > 0.5) ? ndc.z : ndc.z * 0.5 + 0.5);
	}
	if (lo.x < 0.0 || lo.y < 0.0 || hi.x > 1.0 || hi.y > 1.0) {
		return false;
	}
	vec2 size = u_cullDepth.xy;
	ivec2 t0 = ivec2(max(lo * size - vec2(1.0, 1.0), vec2(0.0, 0.0)));
	ivec2 t1 = ivec2(min(hi * size + vec2(1.0, 1.0), size - vec2(1.0, 1.0)));
	int levels = int(u_cullDepth.z);
	int level = 0;
	for (int i = 0; i < 16; ++i) {
		if (level + 1 >= levels || (t1.x - t0.x <= 1 && t1.y - t0.y <= 1)) {
			break;
		}
		++level;
		t0 = t0 / 2;
		t1 = t1 / 2;
	}
	if (t1.x - t0.x > 1 || t1.y - t0.y > 1) {
		return false;
	}
	float farthest = max(
		max(texelFetch(s_depthPyramid, t0, level).x,
		    texelFetch(s_depthPyramid, ivec2(t1.x, t0.y), level).x),
		max(texelFetch(s_depthPyramid, ivec2(t0.x, t1.y), level).x,
		    texelFetch(s_depthPyramid, t1, level).x));
	return nearest > farthest;
}
