// The one guard every post pass applies where it reads the HDR scene
// colour, so a pixel that is not a number or past the half-float range
// stays that one pixel instead of spreading through a blur, a temporal
// history or the exposure average (#1592).
//
// A channel that is NaN reads as 0; the rest clamp to [0, 65504], the
// largest finite half float, so +Inf saturates and a negative reads as 0.
// The NaN test reads the float's bits, because a compiler that assumes
// finite math (FXC, Metal's default) may fold isnan() away, and it comes
// before the clamp, because min and max given a NaN return either operand
// depending on the GPU. ESSL 3.00 is the exception: unsigned bit casts
// move shaderc's output to ES 3.10 with medium-precision targets, which a
// WebGL 2 context refuses, so there the test is isnan(), which ES 3.00
// specifies and ANGLE implements without folding, taken on the whole
// colour: glsl-optimizer lowers it to notEqual(c, c), which ES accepts
// for a vector and refuses for a scalar. Saturating rather than zeroing
// an Inf gives one answer on hardware that stores a half-float overflow
// as Inf and on hardware that stores the largest finite value.

#if BGFX_SHADER_LANGUAGE_ESSL
bvec3 hdr_is_nan(vec3 c) {
    return isnan(c);
}
#else
bool hdr_channel_is_nan(float v) {
    return (floatBitsToUint(v) & 0x7fffffffu) > 0x7f800000u;
}

bvec3 hdr_is_nan(vec3 c) {
    return bvec3(hdr_channel_is_nan(c.r), hdr_channel_is_nan(c.g),
                 hdr_channel_is_nan(c.b));
}
#endif

vec3 finite_hdr(vec3 c) {
    bvec3 nan = hdr_is_nan(c);
    vec3 kept = clamp(c, vec3_splat(0.0), vec3_splat(65504.0));
    return vec3(nan.x ? 0.0 : kept.x, nan.y ? 0.0 : kept.y,
                nan.z ? 0.0 : kept.z);
}
