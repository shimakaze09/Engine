// The clip-depth and uv conventions of the devices, for a stage that goes
// between a position and its place in a texture: rebuilding the position a
// depth texture holds, or finding a position in a shadow map or an image.
//
// The GLSL-family profiles (glsl/essl) run on GL APIs with NDC z in [-1, 1]
// and uv rows bottom up; every other profile (spirv/metal/dx) runs a
// zero-to-one API with uv rows top down. The CPU builds matching projection
// matrices (DeviceCaps::depthZeroToOne), so the mapping keys off the shader
// language.

#ifndef ENGINE_DEPTH_CONVENTION_SH
#define ENGINE_DEPTH_CONVENTION_SH

#if BGFX_SHADER_LANGUAGE_GLSL
#define ENGINE_DEPTH_TO_NDC(d) ((d) * 2.0 - 1.0)
#define ENGINE_CLIP_Z_TO_DEPTH(z) ((z) * 0.5 + 0.5)
#define ENGINE_NDC_XY_TO_UV(xy) ((xy) * 0.5 + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) ((uv) * 2.0 - 1.0)
#else
#define ENGINE_DEPTH_TO_NDC(d) (d)
#define ENGINE_CLIP_Z_TO_DEPTH(z) (z)
// The y-down APIs store a direct render's ndc.y = +1 at texture row v = 0,
// so mapping between ndc and uv flips v (fullscreen.vs.sc explains the
// parity rule). NDC_XY_TO_UV finds a position in a texture a pass drew: a
// shadow map, the G-buffer, the previous frame. Without the flip it reads
// the vertically mirrored texel. UV_TO_NDC_XY undoes the fullscreen stage's
// already-flipped v_texcoord0 before a position is rebuilt; without it
// positions mirror about the view's centre.
#define ENGINE_NDC_XY_TO_UV(xy) (vec2(0.5, -0.5) * (xy) + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) (vec2(2.0, -2.0) * (uv) + vec2(-1.0, 1.0))
#endif

#endif // ENGINE_DEPTH_CONVENTION_SH
