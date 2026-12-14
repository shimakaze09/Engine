// The velocity pass's fragment work, shared by its plain and MASKED
// stages (velocity.fs.sc, velocity_masked.fs.sc): the scene depth it
// keeps a fragment against, and the velocity it writes.
//
// Sampler: the scene depth 0.

// Clip-depth and uv conventions, as deferred_lighting.fs.sc explains them.
#if BGFX_SHADER_LANGUAGE_GLSL
#define ENGINE_DEPTH_TO_NDC(d) ((d) * 2.0 - 1.0)
#define ENGINE_NDC_XY_TO_UV(xy) ((xy) * 0.5 + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) ((uv) * 2.0 - 1.0)
#else
#define ENGINE_DEPTH_TO_NDC(d) (d)
#define ENGINE_NDC_XY_TO_UV(xy) (vec2(0.5, -0.5) * (xy) + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) (vec2(2.0, -2.0) * (uv) + vec2(-1.0, 1.0))
#endif

SAMPLER2D(u_velocityDepth, 0);

// The jittered projection's inverse, from depth back to view distance.
uniform mat4 u_velocityInverseProjection;
// .xy one texel in uv.
uniform vec4 u_velocityTexel;

// A tenth of a percent of the distance: far wider than the rounding
// between vertex stages, far narrower than any gap between two surfaces
// that a reader would see as one in front of the other.
#define kDepthTolerance 0.001

float view_distance(vec2 uv, float depth) {
    vec4 view = mul(u_velocityInverseProjection,
                    vec4(ENGINE_UV_TO_NDC_XY(uv), ENGINE_DEPTH_TO_NDC(depth),
                         1.0));
    return abs(view.z / view.w);
}

// The velocity of the fragment at `fragCoord`, which this frame's and the
// previous frame's clip positions `current` and `previous` place: this
// frame's uv less the previous one's, .z 1. Discards a fragment behind the
// nearest surface drawn there, or one that had no position on screen a
// frame ago.
vec4 velocity_of(vec4 fragCoord, vec4 current, vec4 previous) {
    vec2 uv = fragCoord.xy * u_velocityTexel.xy;
    float nearest = view_distance(uv, texture2DLod(u_velocityDepth, uv, 0.0).r);
    float own = view_distance(uv, fragCoord.z);
    if ((own > nearest * (1.0 + kDepthTolerance)) || (previous.w <= 0.0)) {
        discard;
    }
    vec2 here = ENGINE_NDC_XY_TO_UV(current.xy / current.w);
    vec2 before = ENGINE_NDC_XY_TO_UV(previous.xy / previous.w);
    return vec4(here - before, 1.0, 1.0);
}
