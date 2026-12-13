$input v_velocityCurrent, v_velocityPrevious

// Velocity pass fragment stage: writes how far the surface moved on
// screen since the previous frame, in uv, as this frame's position less
// the previous one's, with .z 1 to say a velocity is there; temporal AA
// reads the previous resolve at the pixel less it. The scene pass drew
// these surfaces through other vertex stages whose depth may differ in
// the last bits, so instead of a depth test the fragment is kept while it
// lies within kDepthTolerance of the nearest surface drawn there,
// measured in view distance. A surface that was behind the camera a frame
// ago has no position on screen to move from: the fragment is discarded,
// and the resolve reprojects the pixel's depth instead.
//
// Sampler: the scene depth 0.

#include <bgfx_shader.sh>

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

void main() {
    vec2 uv = gl_FragCoord.xy * u_velocityTexel.xy;
    float nearest = view_distance(uv, texture2DLod(u_velocityDepth, uv, 0.0).r);
    float own = view_distance(uv, gl_FragCoord.z);
    if ((own > nearest * (1.0 + kDepthTolerance)) ||
        (v_velocityPrevious.w <= 0.0)) {
        discard;
    }
    vec2 current = ENGINE_NDC_XY_TO_UV(v_velocityCurrent.xy / v_velocityCurrent.w);
    vec2 previous = ENGINE_NDC_XY_TO_UV(v_velocityPrevious.xy / v_velocityPrevious.w);
    gl_FragColor = vec4(current - previous, 1.0, 1.0);
}
