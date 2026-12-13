// Shared by the motion blur stages: each pixel's motion and the smear it
// makes. A pixel's motion is the velocity pass's where it wrote one (.z
// 1), else the camera's, found by reprojecting the pixel's depth into the
// previous frame. The smear is that motion over the shutter's share of
// the frame, no longer than the longest the view allows; all of it in
// pixels.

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

// The samplers every stage that measures motion reads, at the units
// motion_blur_pass.cpp binds them to. They are read here as globals: a
// sampler passed into a function as an argument does not keep its
// binding on every backend.
SAMPLER2D(u_mbDepth, 1);
SAMPLER2D(u_mbVelocity, 2);

// This frame's unjittered clip space to the previous frame's.
uniform mat4 u_mbReproject;
// .x the shutter's share of the frame, .y the longest smear in pixels,
// .w 1 while the velocity sampler holds this frame's velocity.
uniform vec4 u_mbParams;
// .xy one texel in uv, .zw the image's size in pixels.
uniform vec4 u_mbTexel;
// .xy one tile texel in uv (one over the tile counts), .z the tile size in
// pixels.
uniform vec4 u_mbTileTexel;

// The uv of the tile texel that covers the image's pixel at `uv`.
vec2 tile_uv(vec2 uv) {
    return (floor(uv * u_mbTexel.zw / u_mbTileTexel.z) + 0.5) *
           u_mbTileTexel.xy;
}

// The smear at `uv`: the surface's motion, scaled by the shutter and
// clamped to the longest smear.
vec2 pixel_smear(vec2 uv) {
    vec3 written = (u_mbParams.w > 0.5)
        ? texture2DLod(u_mbVelocity, uv, 0.0).xyz
        : vec3_splat(0.0);
    vec2 motion = written.xy;
    if (written.z < 0.5) {
        float d = texture2DLod(u_mbDepth, uv, 0.0).r;
        vec4 previous = mul(u_mbReproject,
                            vec4(ENGINE_UV_TO_NDC_XY(uv),
                                 ENGINE_DEPTH_TO_NDC(d), 1.0));
        motion = (previous.w > 0.0)
            ? uv - ENGINE_NDC_XY_TO_UV(previous.xy / previous.w)
            : vec2_splat(0.0);
    }
    vec2 smear = motion * u_mbTexel.zw * u_mbParams.x;
    float length2 = dot(smear, smear);
    float longest = u_mbParams.y;
    return (length2 > longest * longest) ? smear * (longest / sqrt(length2))
                                         : smear;
}
