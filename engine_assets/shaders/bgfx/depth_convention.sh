// The clip-depth and screen-uv conventions a stage that rebuilds a
// position from a depth texture needs (deferred_lighting.fs.sc explains
// them): the GLSL-family profiles run on GL APIs with NDC z in [-1, 1]
// and uv rows bottom up; every other profile runs a zero-to-one API with
// uv rows top down. The CPU builds matching projection matrices
// (DeviceCaps::depthZeroToOne).

#ifndef ENGINE_DEPTH_CONVENTION_SH
#define ENGINE_DEPTH_CONVENTION_SH

#if BGFX_SHADER_LANGUAGE_GLSL
#define ENGINE_DEPTH_TO_NDC(d) ((d) * 2.0 - 1.0)
#define ENGINE_UV_TO_NDC_XY(uv) ((uv) * 2.0 - 1.0)
#else
#define ENGINE_DEPTH_TO_NDC(d) (d)
#define ENGINE_UV_TO_NDC_XY(uv) (vec2(2.0, -2.0) * (uv) + vec2(-1.0, 1.0))
#endif

#endif // ENGINE_DEPTH_CONVENTION_SH
